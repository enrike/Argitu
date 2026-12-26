// SPDX-License-Identifier: GPL-3.0-only
// Test the actual packaged VST3 editor with a minimal host frame/run loop.
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "base/source/fobject.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include <X11/Xlib.h>
#include <dlfcn.h>
#include <cstdio>
#include <cstring>
#include <cstdint>

using namespace Steinberg;
using namespace Steinberg::Vst;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr,"VST3 editor failure at line %d: %s\n",__LINE__,#condition); return 1; } } while(0)

class HostFrame final : public FObject, public IPlugFrame, public Linux::IRunLoop {
public:
 Linux::ITimerHandler* timer=nullptr;
 int registrations=0,unregistrations=0;
 tresult PLUGIN_API resizeView(IPlugView* view,ViewRect* size) override {
  return view&&size?view->onSize(size):kInvalidArgument;
 }
 tresult PLUGIN_API registerEventHandler(Linux::IEventHandler*,Linux::FileDescriptor) override {return kNotImplemented;}
 tresult PLUGIN_API unregisterEventHandler(Linux::IEventHandler*) override {return kNotImplemented;}
 tresult PLUGIN_API registerTimer(Linux::ITimerHandler* t,Linux::TimerInterval ms) override {
  if(!t||timer||!ms)return kResultFalse;
  timer=t;timer->addRef();++registrations;return kResultOk;
 }
 tresult PLUGIN_API unregisterTimer(Linux::ITimerHandler* t) override {
  if(!timer||timer!=t)return kResultFalse;
  timer->release();timer=nullptr;++unregistrations;return kResultOk;
 }
 OBJ_METHODS(HostFrame,FObject)
 DEFINE_INTERFACES
  DEF_INTERFACE(IPlugFrame)
  DEF_INTERFACE(Linux::IRunLoop)
 END_DEFINE_INTERFACES(FObject)
 REFCOUNT_METHODS(FObject)
};
int main(int argc,char** argv){
 CHECK(argc==2);
 void* module=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);
 if(!module){std::fprintf(stderr,"%s\n",dlerror());return 1;}
 auto entry=reinterpret_cast<bool(*)(void*)>(dlsym(module,"ModuleEntry"));
 auto quit=reinterpret_cast<bool(*)()>(dlsym(module,"ModuleExit"));
 auto getFactory=reinterpret_cast<IPluginFactory*(*)()>(dlsym(module,"GetPluginFactory"));
 CHECK(entry&&quit&&getFactory&&entry(module));
 IPluginFactory* factory=getFactory();CHECK(factory);
 IEditController* controller=nullptr;
 for(int32 i=0;i<factory->countClasses();++i){
  PClassInfo info{};
  if(factory->getClassInfo(i,&info)==kResultOk&&!std::strcmp(info.category,kVstComponentControllerClass)){
   CHECK(factory->createInstance(info.cid,IEditController::iid,reinterpret_cast<void**>(&controller))==kResultOk);
   break;
  }
 }
 CHECK(controller);
 auto* application=new HostApplication;
 CHECK(controller->initialize(application)==kResultOk);
 Display* display=XOpenDisplay(nullptr);CHECK(display);
 Window parent=XCreateSimpleWindow(display,DefaultRootWindow(display),0,0,960,560,0,0,0);
 XMapWindow(display,parent);XSync(display,False);
 auto* frame=new HostFrame;
 for(int i=0;i<2;++i){
  IPlugView* view=controller->createView(ViewType::kEditor);CHECK(view);
  CHECK(view->isPlatformTypeSupported(kPlatformTypeX11EmbedWindowID)==kResultTrue);
  CHECK(view->setFrame(frame)==kResultTrue);
  CHECK(view->attached(reinterpret_cast<void*>(static_cast<uintptr_t>(parent)),kPlatformTypeX11EmbedWindowID)==kResultOk);
  CHECK(frame->timer&&frame->registrations==i+1);
  frame->timer->onTimer();
  ViewRect smaller(0,0,720,420);CHECK(view->onSize(&smaller)==kResultTrue);
  frame->timer->onTimer();
  Window root,parentResult,*children=nullptr;unsigned count=0;
  CHECK(XQueryTree(display,parent,&root,&parentResult,&children,&count)&&count==1);
  XWindowAttributes attr{};CHECK(XGetWindowAttributes(display,children[0],&attr));
  CHECK(attr.width==720&&attr.height==420);XFree(children);
  CHECK(view->removed()==kResultOk);
  CHECK(!frame->timer&&frame->unregistrations==i+1);
  view->setFrame(nullptr);view->release();
  CHECK(XQueryTree(display,parent,&root,&parentResult,&children,&count)&&count==0);
  if(children)XFree(children);
 }
 frame->release();XDestroyWindow(display,parent);XCloseDisplay(display);
 CHECK(controller->terminate()==kResultOk);controller->release();application->release();
 factory->release();CHECK(quit());dlclose(module);
 std::puts("VST3 X11 IPlugView, host timer, resize, reopen and teardown: OK");
 return 0;
}
