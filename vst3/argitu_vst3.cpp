// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Enrique Hurtado
#include "argitu_api.h"
#include "public.sdk/source/common/pluginview.h"
#include "public.sdk/source/vst/utility/dataexchange.h"
#include "public.sdk/source/vst/vstaudioeffect.h"
#include "public.sdk/source/vst/vsteditcontroller.h"
#include "public.sdk/source/main/pluginfactory.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "base/source/fstreamer.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <cstring>
#include <mutex>
#include <atomic>
#include <chrono>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {
const FUID processorUID(0xE79F26B2, 0x645A4E13, 0xA0EBFE95, 0xAC12D0C2);
const FUID controllerUID(0x01D190B4, 0xB5804B73, 0xA4200CF8, 0xE07DAC25);
constexpr ParamID bypassID = 10;
constexpr size_t parameterCount = 20;
constexpr int32 stateVersion = 2;
struct Spec {const TChar* name; const TChar* units; double lo,hi,initial; bool logarithmic; bool toggle;};
const std::array<Spec,parameterCount> specs{{
 {STR16("Lift"),STR16("%"),0,100,20,false,false},
 {STR16("Dampen"),STR16("%"),0,100,45,false,false},
 {STR16("Balance"),STR16("%"),-100,100,0,false,false},
 {STR16("Spectral Tilt"),STR16("%"),-100,100,0,false,false},
 {STR16("Bass Contour"),STR16("dB"),-6,6,0,false,false},
 {STR16("Lower limit"),STR16("Hz"),20,20000,20,true,false},
 {STR16("Upper limit"),STR16("Hz"),20,20000,20000,true,false},
 {STR16("Mix"),STR16("%"),0,100,100,false,false},
 {STR16("Output"),STR16("dB"),-24,12,0,false,false},
 {STR16("Delta"),STR16(""),0,1,0,false,true},
 {STR16("Bypass"),STR16(""),0,1,0,false,true},
 {STR16("Detail"),STR16("%"),0,100,50,false,false},
 {STR16("Speed"),STR16("%"),0,100,50,false,false},
 {STR16("Stereo link"),STR16("%"),0,100,100,false,false},
 {STR16("Mid/Side"),STR16(""),0,1,0,false,true},
 {STR16("Zone Sub"),STR16("%"),-100,100,0,false,false},
 {STR16("Zone Mud"),STR16("%"),-100,100,0,false,false},
 {STR16("Zone Box"),STR16("%"),-100,100,0,false,false},
 {STR16("Zone Harsh"),STR16("%"),-100,100,0,false,false},
 {STR16("Zone Sizzle"),STR16("%"),-100,100,0,false,false}
}};
constexpr std::array<uint32,parameterCount> ports{{P_RECOVER,P_TAME,P_BIAS,P_BRIGHTEN,P_BOOST,P_LOW,P_HIGH,P_MIX,P_GAIN,P_DELTA,P_ENABLED,P_DETAIL,P_SPEED,P_LINK,P_MS,P_SUB,P_MUD,P_BOX,P_HARSH,P_SIZZLE}};
size_t slotForPort(uint32 port){for(size_t i=0;i<ports.size();++i)if(ports[i]==port)return i;return ports.size();}
struct Frame {uint32 length;float data[FRAME_FLOATS(KMAX)];};
using Values = std::array<double,parameterCount>;
double clampNormalized(double value) {
 return std::isfinite(value) ? std::clamp(value,0.0,1.0) : 0.0;
}
double plain(size_t i,double n) {
 const auto& s=specs[i]; n=clampNormalized(n);
 if(s.toggle)return n>=.5?1.:0.;
 if(n==0.)return s.lo;
 if(n==1.)return s.hi;
 return s.logarithmic?s.lo*std::pow(s.hi/s.lo,n):s.lo+(s.hi-s.lo)*n;
}
double normalized(size_t i,double p) {
 const auto& s=specs[i]; p=std::isfinite(p)?std::clamp(p,s.lo,s.hi):s.initial;
 return clampNormalized(s.logarithmic?std::log(p/s.lo)/std::log(s.hi/s.lo):(p-s.lo)/(s.hi-s.lo));
}
Values initialValues() {
 Values v{}; for(size_t i=0;i<v.size();++i)v[i]=normalized(i,specs[i].initial);
 return v;
}
bool readState(IBStream* state,Values& v) {
 if(!state)return false;
 IBStreamer stream(state,kLittleEndian);
 int32 version=0; if(!stream.readInt32(version)||version!=stateVersion)return false;
 Values next{};
 for(auto& n:next)if(!stream.readDouble(n)||!std::isfinite(n))return false;
 for(auto& n:next)n=clampNormalized(n);
 v=next;return true;
}
bool writeState(IBStream* state,const Values& v) {
 if(!state)return false;
 IBStreamer stream(state,kLittleEndian);
 if(!stream.writeInt32(stateVersion))return false;
 for(auto n:v)if(!stream.writeDouble(n))return false;
 return true;
}
class ArgituParameter final : public RangeParameter {
 size_t slot_;
public:
 explicit ArgituParameter(size_t i)
 : RangeParameter(specs[i].name,static_cast<ParamID>(i),specs[i].units,
   specs[i].lo,specs[i].hi,specs[i].initial,specs[i].toggle?1:0,
   ParameterInfo::kCanAutomate | (i==bypassID?ParameterInfo::kIsBypass:0)),
   slot_(i) {
    info.defaultNormalizedValue=valueNormalized=normalized(i,specs[i].initial);
    setPrecision(specs[i].toggle?0:1);
 }
 ParamValue toPlain(ParamValue n) const override {return plain(slot_,n);}
 ParamValue toNormalized(ParamValue p) const override {return normalized(slot_,p);}
};
class Editor;
class Controller final : public EditController, public IDataExchangeReceiver {
 std::mutex frameMutex_;
 Frame frame_{};
 uint64 serial_=0;

 DataExchangeReceiverHandler receiver_{this};
 Editor* editor_=nullptr;
public:
 static FUnknown* createInstance(void*) {return static_cast<IEditController*>(new Controller);}
 tresult PLUGIN_API initialize(FUnknown* context) override {
  if(EditController::initialize(context)!=kResultOk)return kResultFalse;
  for(size_t i=0;i<parameterCount;++i)parameters.addParameter(new ArgituParameter(i));
  return kResultOk;
 }
 tresult PLUGIN_API setComponentState(IBStream* state) override {
  Values v{}; if(!readState(state,v))return kResultFalse;
  for(size_t i=0;i<v.size();++i)setParamNormalized(static_cast<ParamID>(i),v[i]);
  return kResultOk;
 }
 tresult PLUGIN_API setParamNormalized(ParamID tag,ParamValue value) override;
 IPlugView* PLUGIN_API createView(FIDString name) override;
 void requestTelemetry(bool active){
  if(auto* msg=allocateMessage()){
   msg->setMessageID(active?"Argitu.UI.Open":"Argitu.UI.Close");
   sendMessage(msg);msg->release();
  }
 }
 void editorOpened(Editor* e){editor_=e;requestTelemetry(true);}
 void editorClosed(Editor* e){
  if(editor_==e){editor_=nullptr;requestTelemetry(false);std::lock_guard<std::mutex> lock(frameMutex_);frame_.length=0;++serial_;}
 }
 bool readFrame(Frame& f,uint64& serial){
  std::lock_guard<std::mutex> lock(frameMutex_);
  if(serial==serial_)return false; f=frame_;serial=serial_;return true;
 }
 tresult PLUGIN_API notify(IMessage* msg) override {
  if(receiver_.onMessage(msg))return kResultOk;
  return EditController::notify(msg);
 }
 void PLUGIN_API queueOpened(DataExchangeUserContextID,uint32,TBool& background) override {background=false;}
 void PLUGIN_API queueClosed(DataExchangeUserContextID) override {}
 void PLUGIN_API onDataExchangeBlocksReceived(DataExchangeUserContextID,uint32 count,DataExchangeBlock* blocks,TBool) override{
  for(uint32 i=0;i<count;++i)if(blocks[i].size>=sizeof(Frame)&&blocks[i].data){
   Frame f{};std::memcpy(&f,blocks[i].data,sizeof f);
   if(f.length<F_HEADER||f.length>FRAME_FLOATS(KMAX))continue;
   std::lock_guard<std::mutex> lock(frameMutex_);frame_=f;++serial_;
  }
 }
 OBJ_METHODS(Controller,EditController)
 DEFINE_INTERFACES
  DEF_INTERFACE(IDataExchangeReceiver)
 END_DEFINE_INTERFACES(EditController)
 REFCOUNT_METHODS(EditController)
};
#if defined(__linux__)
// A separate ref-counted handler avoids a view/host lifetime cycle.
class X11Timer final : public FObject, public Linux::ITimerHandler {
 void (*tick_)(void*);
 void* context_;
public:
 X11Timer(void (*tick)(void*),void* context):tick_(tick),context_(context){}
 void detach(){context_=nullptr;}
 void PLUGIN_API onTimer() override {if(context_)tick_(context_);}
 OBJ_METHODS(X11Timer,FObject)
 DEFINE_INTERFACES
  DEF_INTERFACE(Linux::ITimerHandler)
 END_DEFINE_INTERFACES(FObject)
 REFCOUNT_METHODS(FObject)
};
#endif
class Editor final : public CPluginView {
 Controller* controller_;
 void* ui_=nullptr;
 std::array<bool,parameterCount> grabbed_{};
 uint64 serial_=0;
 std::chrono::steady_clock::time_point lastRequest_{};
 bool requested_=true;
#if defined(__linux__)
 Linux::IRunLoop* runLoop_=nullptr;
 X11Timer* timer_=nullptr;
 static void tick(void* handle){auto& e=*static_cast<Editor*>(handle);if(e.ui_)argitu_ui_tick(e.ui_);}
 bool startTimer(){
  // Hosts expose the run loop via IPlugFrame or the controller host context.
  if(plugFrame)plugFrame->queryInterface(Linux::IRunLoop::iid,reinterpret_cast<void**>(&runLoop_));
  if(!runLoop_&&controller_->getHostContext())controller_->getHostContext()->queryInterface(Linux::IRunLoop::iid,reinterpret_cast<void**>(&runLoop_));
  if(!runLoop_)return false;
  timer_=new X11Timer(tick,this);
  if(runLoop_->registerTimer(timer_,33)==kResultOk)return true;
  timer_->detach();timer_->release();timer_=nullptr;runLoop_->release();runLoop_=nullptr;return false;
 }
 void stopTimer(){
  if(timer_){timer_->detach();runLoop_->unregisterTimer(timer_);timer_->release();timer_=nullptr;}
  if(runLoop_){runLoop_->release();runLoop_=nullptr;}
 }
#endif
 static void write(LV2UI_Controller handle,uint32 port,uint32 size,uint32 format,const void* bytes){
  auto& e=*static_cast<Editor*>(handle);size_t i=slotForPort(port);
  if(i>=parameterCount||size!=sizeof(float)||format||!bytes)return;
  float v;std::memcpy(&v,bytes,sizeof v);
  double n=normalized(i,i==bypassID?1-v:v);ParamID id=static_cast<ParamID>(i);
  if(!e.grabbed_[i])e.controller_->beginEdit(id);
  e.controller_->setParamNormalized(id,n);e.controller_->performEdit(id,n);
  if(!e.grabbed_[i])e.controller_->endEdit(id);
 }
 static void touch(LV2UI_Feature_Handle handle,uint32 port,bool grabbed){
  auto& e=*static_cast<Editor*>(handle);size_t i=slotForPort(port);
  if(i>=parameterCount||e.grabbed_[i]==grabbed)return;
  e.grabbed_[i]=grabbed;
  if(grabbed)e.controller_->beginEdit(static_cast<ParamID>(i));
  else e.controller_->endEdit(static_cast<ParamID>(i));
 }
 static int resize(LV2UI_Feature_Handle handle,int w,int h){
  auto& e=*static_cast<Editor*>(handle);
  ViewRect r(0,0,w,h);
  return e.plugFrame&&e.plugFrame->resizeView(&e,&r)==kResultOk?0:1;
 }
 static void poll(void* handle){
  auto& e=*static_cast<Editor*>(handle);
  const auto now=std::chrono::steady_clock::now();
  if(now-e.lastRequest_>=std::chrono::milliseconds(500)){
   const bool visible=argitu_ui_visible(e.ui_)!=0;
   if(visible||e.requested_)e.controller_->requestTelemetry(visible);
   e.requested_=visible;e.lastRequest_=now;
  }
  if(e.requested_){Frame f{};if(e.controller_->readFrame(f,e.serial_))argitu_ui_frame(e.ui_,f.data,f.length);}
 }
 LV2UI_Touch touch_{this,touch};
 LV2UI_Resize resize_{this,resize};
public:
 explicit Editor(Controller* c):controller_(c){controller_->addRef();setRect(ViewRect(0,0,960,560));}
 ~Editor() override {if(ui_)removed();controller_->release();}
 tresult PLUGIN_API isPlatformTypeSupported(FIDString type) override {
  #if defined(__APPLE__)
  return type&&!std::strcmp(type,kPlatformTypeNSView)?kResultTrue:kResultFalse;
#elif defined(__linux__)
  return type&&!std::strcmp(type,kPlatformTypeX11EmbedWindowID)?kResultTrue:kResultFalse;
#else
  return type&&!std::strcmp(type,kPlatformTypeHWND)?kResultTrue:kResultFalse;
#endif
 }
 tresult PLUGIN_API attached(void* parent,FIDString type) override {
  if(ui_||!parent||isPlatformTypeSupported(type)!=kResultTrue)return kResultFalse;
  if(CPluginView::attached(parent,type)!=kResultOk)return kResultFalse;
  ui_=argitu_ui_open(parent,write,this,&touch_,&resize_,rect.getWidth(),rect.getHeight());
  if(!ui_){CPluginView::removed();return kResultFalse;}
  requested_=true;lastRequest_=std::chrono::steady_clock::now();
  controller_->editorOpened(this);
  for(size_t i=0;i<parameterCount;++i)update(static_cast<ParamID>(i),controller_->getParamNormalized(static_cast<ParamID>(i)));
  argitu_ui_set_poll(ui_,poll,this);
#if defined(__linux__)
  if(!startTimer()){removed();return kResultFalse;}
#endif
  return kResultOk;
 }
 tresult PLUGIN_API removed() override{
 #if defined(__linux__)
  stopTimer();
 #endif
  controller_->editorClosed(this);
  if(ui_){argitu_ui_close(ui_);ui_=nullptr;}
  return CPluginView::removed();
 }
 tresult PLUGIN_API onSize(ViewRect* r) override {
  if(!r)return kInvalidArgument;
  auto status=CPluginView::onSize(r);
  if(ui_)argitu_ui_resize(ui_,r->getWidth(),r->getHeight());
  return status;
 }
 tresult PLUGIN_API canResize() override {return kResultTrue;}
 tresult PLUGIN_API checkSizeConstraint(ViewRect* r) override {
  if(!r)return kInvalidArgument;
  const int w=std::clamp<int>(r->getWidth(),720,1920);
  r->right=r->left+w;r->bottom=r->top+w*560/960;return kResultTrue;
 }
 tresult PLUGIN_API onWheel(float d) override {if(!ui_)return kResultFalse;argitu_ui_wheel(ui_,d);return kResultTrue;}
 void update(ParamID id,double n){
  if(ui_&&id<parameterCount){double value=plain(id,n);argitu_ui_param(ui_,ports[id],static_cast<float>(id==bypassID?1-value:value));}
 }
};
tresult PLUGIN_API Controller::setParamNormalized(ParamID tag,ParamValue value){
 const auto r=EditController::setParamNormalized(tag,value);
 if(r==kResultOk&&editor_)editor_->update(tag,value);
 return r;
}
IPlugView* PLUGIN_API Controller::createView(FIDString name){
 return name&&!std::strcmp(name,ViewType::kEditor)?new Editor(this):nullptr;
}
// Evaluate normalized automation at the actual spectral frame boundary. No
// allocation in the processing callback, including on parameter-only flushes.
struct Curve {
 IParamValueQueue* queue=nullptr;
 int32 index=0,previousOffset=-1,nextOffset=0;
 double previous=0,next=0;
 bool pending=false;
 void advance(){
  pending=false;
  if(!queue)return;
  while(index<queue->getPointCount()){
   if(queue->getPoint(index++,nextOffset,next)==kResultTrue){
    next=clampNormalized(next);pending=true;return;
   }
  }
 }
 void start(IParamValueQueue* q,double value){
  queue=q;index=0;previousOffset=-1;previous=value;advance();
 }
 double at(int32 offset,bool toggle) {
  while(pending && nextOffset<=offset){
   previous=next;previousOffset=nextOffset;advance();
  }
  if(!pending||toggle||nextOffset<=previousOffset)return previous;
  const double t=std::clamp(double(offset-previousOffset)/double(nextOffset-previousOffset),0.,1.);
  return previous+t*(next-previous);
 }
};
class Processor final : public AudioEffect {
 const LV2_Descriptor* desc_=lv2_descriptor(0);
 LV2_Handle dsp_=nullptr;
 FUnknown* context_=nullptr;
 std::array<float,P_COUNT> controls_{};
 Values values_=initialValues();
 float latency_=0,loudness_=0;
 std::atomic<int> uiRequest_{0};
 DataExchangeHandler exchange_{this,[](DataExchangeHandler::Config& c,const ProcessSetup&){c.blockSize=sizeof(Frame);c.numBlocks=8;c.alignment=32;return true;}};
 void freeDSP(){if(dsp_){desc_->cleanup(dsp_);dsp_=nullptr;}}
 bool create(double rate){
  freeDSP();dsp_=desc_->instantiate(desc_,rate,nullptr,nullptr);
  if(!dsp_)return false;
  for(auto p:ports)desc_->connect_port(dsp_,p,&controls_[p]);
  desc_->connect_port(dsp_,P_LATENCY,&latency_);
  desc_->connect_port(dsp_,P_LOUDNESS,&loudness_);
  for(size_t i=0;i<parameterCount;++i)controls_[ports[i]]=static_cast<float>(i==bypassID?1-plain(i,values_[i]):plain(i,values_[i]));
  desc_->activate(dsp_);desc_->run(dsp_,0);return true;
 }
public:
 Processor(){setControllerClass(controllerUID);}
 ~Processor() override{freeDSP();}
 static FUnknown* createInstance(void*) {return static_cast<IAudioProcessor*>(new Processor);}
 tresult PLUGIN_API initialize(FUnknown* context) override {
  if(AudioEffect::initialize(context)!=kResultOk)return kResultFalse;context_=context;
  addAudioInput(STR16("Stereo input"),SpeakerArr::kStereo);
  addAudioOutput(STR16("Stereo output"),SpeakerArr::kStereo);
  return kResultOk;
 }
 tresult PLUGIN_API connect(IConnectionPoint* other) override{
  const auto r=AudioEffect::connect(other);if(r==kResultOk)exchange_.onConnect(other,context_);return r;
 }
 tresult PLUGIN_API disconnect(IConnectionPoint* other) override{
  uiRequest_.store(-1,std::memory_order_relaxed);
  exchange_.onDisconnect(other);return AudioEffect::disconnect(other);
 }
 tresult PLUGIN_API notify(IMessage* msg) override {
  const auto* id=msg?msg->getMessageID():nullptr;
  if(id&&!std::strcmp(id,"Argitu.UI.Open")){uiRequest_.store(1,std::memory_order_relaxed);return kResultOk;}
  if(id&&!std::strcmp(id,"Argitu.UI.Close")){uiRequest_.store(-1,std::memory_order_relaxed);return kResultOk;}
  return AudioEffect::notify(msg);
 }
 tresult PLUGIN_API setBusArrangements(SpeakerArrangement* in,int32 ni,SpeakerArrangement* out,int32 no) override {
  if(ni!=1||no!=1||!in||!out||in[0]!=SpeakerArr::kStereo||out[0]!=SpeakerArr::kStereo)return kResultFalse;
  return AudioEffect::setBusArrangements(in,ni,out,no);
 }
 tresult PLUGIN_API setupProcessing(ProcessSetup& setup) override {
  const auto status=AudioEffect::setupProcessing(setup);
  if(status!=kResultOk)return status;
  return create(setup.sampleRate)?kResultOk:kOutOfMemory;
 }
 tresult PLUGIN_API setActive(TBool active) override {
  if(active){
   if(!dsp_&&!create(processSetup.sampleRate))return kOutOfMemory;
   desc_->activate(dsp_);exchange_.onActivate(processSetup);
  }else exchange_.onDeactivate();
  return AudioEffect::setActive(active);
 }
 tresult PLUGIN_API setProcessing(TBool processing) override {
  if(processing&&dsp_)desc_->activate(dsp_);
  return kResultOk;
 }
 uint32 PLUGIN_API getLatencySamples() override {return static_cast<uint32>(latency_);}
 uint32 PLUGIN_API getTailSamples() override {return 4*getLatencySamples();}
 tresult PLUGIN_API canProcessSampleSize(int32 size) override {return size==kSample32?kResultTrue:kResultFalse;}
 tresult PLUGIN_API setState(IBStream* state) override {return readState(state,values_)?kResultOk:kResultFalse;}
 tresult PLUGIN_API getState(IBStream* state) override {return writeState(state,values_)?kResultOk:kResultFalse;}
 tresult PLUGIN_API process(ProcessData& data) override {
  std::array<IParamValueQueue*,parameterCount> queues{};
  if(auto* changes=data.inputParameterChanges){
   for(int32 i=0;i<changes->getParameterCount();++i){
    auto* q=changes->getParameterData(i);
    if(q&&q->getParameterId()<parameterCount)queues[q->getParameterId()]=q;
   }
  }
  if(data.numSamples<=0||data.numInputs==0||data.numOutputs==0){
   for(size_t i=0;i<parameterCount;++i){
    if(auto* q=queues[i]){int32 offset;ParamValue n;
     if(q->getPointCount()>0&&q->getPoint(q->getPointCount()-1,offset,n)==kResultTrue)values_[i]=clampNormalized(n);
    }
   }
   return kResultOk;
  }
  if(!dsp_||data.symbolicSampleSize!=kSample32||!data.inputs||!data.outputs||
     data.inputs[0].numChannels!=2||data.outputs[0].numChannels!=2)return kResultFalse;
  const int request=uiRequest_.exchange(0,std::memory_order_relaxed);
  if(request)argitu_request_ui(dsp_,request>0);
  auto& ib=data.inputs[0];auto& ob=data.outputs[0];
  const float* in[2]={nullptr,nullptr};float* out[2]={nullptr,nullptr};
  for(int c=0;c<2;++c){
   if(ib.channelBuffers32 && !(ib.silenceFlags&(uint64(1)<<c)))in[c]=ib.channelBuffers32[c];
   if(ob.channelBuffers32)out[c]=ob.channelBuffers32[c];
  }
  std::array<Curve,parameterCount> curves{};
  for(size_t i=0;i<parameterCount;++i)curves[i].start(queues[i],values_[i]);
  std::array<float,256> zero{},sinkL{},sinkR{};
  for(int32 pos=0;pos<data.numSamples;){
   const auto count=std::min<int32>(data.numSamples-pos,64);
   const auto end=pos+count-1;
   for(size_t i=0;i<parameterCount;++i){
    values_[i]=curves[i].at(end,specs[i].toggle);
    auto v=plain(i,values_[i]);controls_[ports[i]]=static_cast<float>(i==bypassID?1-v:v);
   }
   desc_->connect_port(dsp_,P_IN_L,const_cast<float*>(in[0]?in[0]+pos:zero.data()));
   desc_->connect_port(dsp_,P_IN_R,const_cast<float*>(in[1]?in[1]+pos:zero.data()));
   desc_->connect_port(dsp_,P_OUT_L,out[0]?out[0]+pos:sinkL.data());
   desc_->connect_port(dsp_,P_OUT_R,out[1]?out[1]+pos:sinkR.data());
   desc_->run(dsp_,static_cast<uint32>(count));
   if(argitu_frame_ready(dsp_)){
    Frame frame{};frame.length=argitu_take_frame(dsp_,frame.data,FRAME_FLOATS(KMAX));
    auto block=exchange_.getCurrentOrNewBlock();
    if(block.blockID!=InvalidDataExchangeBlockID&&block.data){
     if(block.size>=sizeof frame){std::memcpy(block.data,&frame,sizeof frame);exchange_.sendCurrentBlock();}
     else exchange_.discardCurrentBlock();
    }
   }
   pos+=count;
  }
  ob.silenceFlags=0;
  for(int c=0;c<2;++c){
   bool silent=true;
   if(out[c])for(int32 i=0;i<data.numSamples;++i)if(out[c][i]!=0.f){silent=false;break;}
   if(silent)ob.silenceFlags|=(uint64(1)<<c);
  }
  return kResultOk;
 }
};
} // namespace

BEGIN_FACTORY_DEF("Enrique Hurtado","https://www.ixi-audio.net/","")
 DEF_CLASS2(INLINE_UID_FROM_FUID(processorUID),PClassInfo::kManyInstances,
  kVstAudioEffectClass,"Argitu",Vst::kDistributable,"Fx|EQ","2.0.4",kVstVersionString,Processor::createInstance)
 DEF_CLASS2(INLINE_UID_FROM_FUID(controllerUID),PClassInfo::kManyInstances,
  kVstComponentControllerClass,"Argitu Controller",0,"","2.0.4",kVstVersionString,Controller::createInstance)
END_FACTORY
