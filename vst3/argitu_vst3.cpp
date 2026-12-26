// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Enrique Hurtado
#include "dsp/argitu_dsp.h"
#include "public.sdk/source/vst/vstaudioeffect.h"
#include "public.sdk/source/vst/vsteditcontroller.h"
#include "public.sdk/source/main/pluginfactory.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "base/source/fstreamer.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {
const FUID processorUID(0xB29B5078, 0xA9E74530, 0xAF893BB0, 0x44BBB0D1);
const FUID controllerUID(0x5EDE2F82, 0x82EF4C6E, 0xB107F40A, 0x5FBF2049);
constexpr ParamID bypassID = ARGITU_PARAM_COUNT;
constexpr size_t parameterCount = ARGITU_PARAM_COUNT + 1;
constexpr int32 stateVersion = 1;
struct Spec {const TChar* name; const TChar* units; double lo,hi,initial; bool logarithmic; bool toggle;};
const std::array<Spec,parameterCount> specs{{
 {STR16("Lift"),STR16("%"),0,100,20,false,false},
 {STR16("Dampen"),STR16("%"),0,100,25,false,false},
 {STR16("Balance"),STR16("%"),-100,100,0,false,false},
 {STR16("Spectral Tilt"),STR16("%"),-100,100,0,false,false},
 {STR16("Bass Contour"),STR16("dB"),-50,50,0,false,false},
 {STR16("Lower limit"),STR16("Hz"),20,20000,20,true,false},
 {STR16("Upper limit"),STR16("Hz"),20,20000,20000,true,false},
 {STR16("Mix"),STR16("%"),0,100,100,false,false},
 {STR16("Output"),STR16("dB"),-24,12,0,false,false},
 {STR16("Delta"),STR16(""),0,1,0,false,true},
 {STR16("Bypass"),STR16(""),0,1,0,false,true}
}};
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
class Controller final : public EditController {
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
};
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
 std::unique_ptr<ArgituDSP,decltype(&argitu_destroy)> dsp_{nullptr,argitu_destroy};
 Values values_=initialValues();
public:
 Processor(){setControllerClass(controllerUID);}
 static FUnknown* createInstance(void*) {return static_cast<IAudioProcessor*>(new Processor);}
 tresult PLUGIN_API initialize(FUnknown* context) override {
  if(AudioEffect::initialize(context)!=kResultOk)return kResultFalse;
  addAudioInput(STR16("Stereo input"),SpeakerArr::kStereo);
  addAudioOutput(STR16("Stereo output"),SpeakerArr::kStereo);
  return kResultOk;
 }
 tresult PLUGIN_API setBusArrangements(SpeakerArrangement* in,int32 ni,SpeakerArrangement* out,int32 no) override {
  if(ni!=1||no!=1||!in||!out||in[0]!=SpeakerArr::kStereo||out[0]!=SpeakerArr::kStereo)return kResultFalse;
  return AudioEffect::setBusArrangements(in,ni,out,no);
 }
 tresult PLUGIN_API setupProcessing(ProcessSetup& setup) override {
  const auto status=AudioEffect::setupProcessing(setup);
  if(status!=kResultOk)return status;
  dsp_.reset(argitu_create(setup.sampleRate));
  return dsp_?kResultOk:kOutOfMemory;
 }
 tresult PLUGIN_API setActive(TBool active) override {
  if(active){
   if(!dsp_)dsp_.reset(argitu_create(processSetup.sampleRate));
   if(!dsp_)return kOutOfMemory;
   argitu_reset(dsp_.get());
  }
  return AudioEffect::setActive(active);
 }
 tresult PLUGIN_API setProcessing(TBool processing) override {
  if(processing&&dsp_)argitu_reset(dsp_.get());
  return kResultOk;
 }
 uint32 PLUGIN_API getLatencySamples() override {return ARGITU_LATENCY;}
 uint32 PLUGIN_API getTailSamples() override {return 2*ARGITU_LATENCY;}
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
  auto& ib=data.inputs[0];auto& ob=data.outputs[0];
  const float* in[2]={nullptr,nullptr};float* out[2]={nullptr,nullptr};
  for(int c=0;c<2;++c){
   if(ib.channelBuffers32 && !(ib.silenceFlags&(uint64(1)<<c)))in[c]=ib.channelBuffers32[c];
   if(ob.channelBuffers32)out[c]=ob.channelBuffers32[c];
  }
  std::array<Curve,parameterCount> curves{};
  for(size_t i=0;i<parameterCount;++i)curves[i].start(queues[i],values_[i]);
  for(int32 pos=0;pos<data.numSamples;){
   const auto count=std::min<int32>(data.numSamples-pos,static_cast<int32>(argitu_frames_until_update(dsp_.get())));
   const auto end=pos+count-1;
   std::array<float,ARGITU_PARAM_COUNT> params{};
   for(size_t i=0;i<parameterCount;++i){
    values_[i]=curves[i].at(end,specs[i].toggle);
    if(i<ARGITU_PARAM_COUNT)params[i]=static_cast<float>(plain(i,values_[i]));
   }
   if(values_[bypassID]>=.5){params[ARGITU_MIX]=0;params[ARGITU_OUTPUT]=0;params[ARGITU_DELTA]=0;}
   argitu_process(dsp_.get(),static_cast<uint32_t>(count),in[0]?in[0]+pos:nullptr,in[1]?in[1]+pos:nullptr,
      out[0]?out[0]+pos:nullptr,out[1]?out[1]+pos:nullptr,params.data());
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
  kVstAudioEffectClass,"Argitu",Vst::kDistributable,"Fx|EQ","0.1.0",kVstVersionString,Processor::createInstance)
 DEF_CLASS2(INLINE_UID_FROM_FUID(controllerUID),PClassInfo::kManyInstances,
  kVstComponentControllerClass,"Argitu Controller",0,"","0.1.0",kVstVersionString,Controller::createInstance)
END_FACTORY
