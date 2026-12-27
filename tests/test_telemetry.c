/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>
#include "../src/argitu.c"
enum { N=256 };
typedef struct {
    LV2_Atom_Sequence seq;
    LV2_Atom_Event event;
    int32_t value, pad;
} Request;
static uint32_t map_uri(void *h,const char *uri) {
    (void)h;
    if(!strcmp(uri,LV2_ATOM__Float))return 1;
    if(!strcmp(uri,LV2_ATOM__Vector))return 2;
    if(!strcmp(uri,LV2_ATOM__Sequence))return 3;
    if(!strcmp(uri,LV2_ATOM__Int))return 4;
    return 0;
}
static void request(Request *q,int active) {
    q->seq.atom.size=sizeof q->seq.body+sizeof q->event+8;
    q->event.body.type=4;q->event.body.size=sizeof q->value;q->value=active;
}
int main(void) {
    LV2_URID_Map map={NULL,map_uri};
    LV2_Feature feature={LV2_URID__map,&map};
    const LV2_Feature *features[]={&feature,NULL};
    Aire *a=instantiate(NULL,48000,NULL,features),*b=instantiate(NULL,48000,NULL,features);
    assert(a&&b);
    float l[N],r[N],ol[2][N],orr[2][N],tame=55,recover=25,loud[2],f[FRAME_FLOATS(KMAX)];
    Aire *p[]={a,b};
    Request q={0};q.seq.atom.type=3;q.seq.atom.size=sizeof q.seq.body;
    connect_port(b,P_UI_REQUEST,&q);
    for(int j=0;j<2;j++){
        connect_port(p[j],P_IN_L,l);connect_port(p[j],P_IN_R,r);
        connect_port(p[j],P_OUT_L,ol[j]);connect_port(p[j],P_OUT_R,orr[j]);
        connect_port(p[j],P_TAME,&tame);connect_port(p[j],P_RECOVER,&recover);
        connect_port(p[j],P_LOUDNESS,&loud[j]);activate(p[j]);
    }
    unsigned opened=0,reopened=0,renewed=0;
    for(int k=0;k<700;k++){
        if(k==10)request(&q,1);         /* LV2 atom */
        if(k==60)request(&q,0);
        if(k==80)argitu_request_ui(b,1); /* VST3 request */
        if(k==160)argitu_request_ui(b,1);
        if(k==620)request(&q,1);
        for(int i=0;i<N;i++){
            int t=k*N+i;l[i]=.2f*sinf(t*.091f)+.05f*cosf(t*.31f);r[i]=.15f*cosf(t*.041f);
        }
        run(a,N);run(b,N);
        q.seq.atom.size=sizeof q.seq.body;
        assert(!memcmp(ol[0],ol[1],sizeof ol[0])&&!memcmp(orr[0],orr[1],sizeof orr[0]));
        assert(loud[0]==loud[1]);
        assert(!argitu_frame_ready(a)&&!argitu_take_frame(a,f,FRAME_FLOATS(KMAX)));
        int ready=argitu_frame_ready(b);
        unsigned len=argitu_take_frame(b,f,FRAME_FLOATS(KMAX));
        assert((len!=0)==(ready!=0));
        if(k<10||(k>=60&&k<80)||(k>=540&&k<620))assert(!len);
        if(k>=10&&k<60)opened+=len!=0;
        if(k>=80&&k<160)reopened+=len!=0;
        if(k>=620)renewed+=len!=0;
    }
    assert(opened&&reopened&&renewed);
    cleanup(a);cleanup(b);
    puts("Argitu: UI request, close, reopen, lease expiry and identical audio verified");
    return 0;
}
