/* SPDX-License-Identifier: GPL-3.0-only */
#include "argitu_api.h"
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define CHECK(condition) do { if (!(condition)) { fprintf(stderr,"X11 editor failure at line %d: %s\n",__LINE__,#condition); return 1; } } while(0)
typedef struct { unsigned writes, polls, grabs, releases; uint32_t port; float value; int width,height; } State;
static void write_param(LV2UI_Controller handle, uint32_t port, uint32_t size, uint32_t format, const void *value) {
    State *s=handle; if(size==sizeof(float)&&!format) { ++s->writes; s->port=port; memcpy(&s->value,value,sizeof(float)); }
}
static void touch_param(LV2UI_Feature_Handle handle,uint32_t port,bool grabbed) {
    State *s=handle; (void)port; if(grabbed)++s->grabs;else ++s->releases;
}
static int request_resize(LV2UI_Feature_Handle handle,int w,int h) {
    State *s=handle; s->width=w;s->height=h;return 0;
}
static void poll(void *handle) { ++((State*)handle)->polls; }
static void click(Display *display,Window child,int x,int y) {
    XEvent event={0};
    event.xbutton.type=ButtonPress;event.xbutton.display=display;event.xbutton.window=child;
    event.xbutton.root=DefaultRootWindow(display);event.xbutton.x=x;event.xbutton.y=y;
    event.xbutton.button=Button1;event.xbutton.same_screen=True;
    XSendEvent(display,child,False,ButtonPressMask,&event);
    event.xbutton.type=ButtonRelease;event.xbutton.state=Button1Mask;
    XSendEvent(display,child,False,ButtonReleaseMask,&event);
    XSync(display,False);
}
int main(void) {
    Display *display=XOpenDisplay(NULL);CHECK(display);
    Window parent=XCreateSimpleWindow(display,DefaultRootWindow(display),0,0,960,560,0,0,0);
    XMapWindow(display,parent);XSync(display,False);
    State state={0};
    LV2UI_Touch touch={&state,touch_param};
    LV2UI_Resize resize={&state,request_resize};
    void *ui=argitu_ui_open((void*)(uintptr_t)parent,write_param,&state,&touch,&resize,960,560);
    CHECK(ui);
    argitu_ui_set_poll(ui,poll,&state);
    argitu_ui_param(ui,P_TAME,65.f);
    float frame[FRAME_FLOATS(KMAX)]={0};
    frame[F_BANDS]=64;frame[F_LOUDNESS]=-1;frame[F_PEAK_IN]=.5f;frame[F_PEAK_OUT]=.4f;
    for(int k=0;k<64;++k)frame[F_HEADER+k]=-45.f;
    argitu_ui_frame(ui,frame,FRAME_FLOATS(64));argitu_ui_tick(ui);
    CHECK(state.polls==1);
    Window root,parent_return,*children=NULL;unsigned count=0;
    CHECK(XQueryTree(display,parent,&root,&parent_return,&children,&count)&&count==1);
    Window child=children[0];XFree(children);
    Atom embed=XInternAtom(display,"_XEMBED_INFO",False),type;int format;unsigned long items,remaining;unsigned char* bytes=NULL;
    CHECK(XGetWindowProperty(display,child,embed,0,2,False,embed,&type,&format,&items,&remaining,&bytes)==Success);
    CHECK(type==embed&&format==32&&items==2&&bytes&&((unsigned long*)bytes)[1]==1);
    XFree(bytes);
    click(display,child,127,443);argitu_ui_tick(ui);
    CHECK(state.writes==1&&state.port==P_TAME&&fabsf(state.value-75.f)<=1.f);
    CHECK(state.grabs==1&&state.releases==1);
    click(display,child,833,41);argitu_ui_tick(ui);
    CHECK(state.width==720&&state.height==420);
    XWindowAttributes attr;
    CHECK(XGetWindowAttributes(display,child,&attr)&&attr.width==960&&attr.height==560);
    XResizeWindow(display,parent,720,420);XSync(display,False);
    argitu_ui_resize(ui,720,420);argitu_ui_tick(ui);
    CHECK(XGetWindowAttributes(display,child,&attr)&&attr.width==720&&attr.height==420);
    argitu_ui_close(ui);
    CHECK(XQueryTree(display,parent,&root,&parent_return,&children,&count)&&count==0);
    if(children)XFree(children);
    ui=argitu_ui_open((void*)(uintptr_t)parent,write_param,&state,&touch,&resize,720,420);
    CHECK(ui);argitu_ui_tick(ui);argitu_ui_close(ui);
    XDestroyWindow(display,parent);XCloseDisplay(display);
    puts("X11 editor embedded window, live frame, touch/automation, resize and teardown: OK");
    return 0;
}
