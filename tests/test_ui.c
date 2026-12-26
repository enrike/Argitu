/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include "../src/argitu_ui.c"

int main(void) {
    Ui u = {0};
    u.sc=1; u.pw=W; u.ph=H; u.zoom=u.requested_zoom=100;
    u.drag=u.hover=u.last_hit=HIT_NONE;
    for (int p=0; p<P_COUNT; ++p) { float lo,hi; limits(p,&lo,&hi,&u.v[p]); }
    copy_slot(&u,u.slot,u.v);

    /* Each control has its own hit target, consistent with the new layout. */
    for (int i=0;i<NCTL;++i) assert(pick(&u,ctl[i].x+CONTROL_W/2,ctl[i].y+29)==i);
    for (int i=0;i<ZONES;++i) assert(pick(&u,(zone_edge(i)+zone_edge(i+1))/2,ZY+ZH/2)==HIT_ZONE+i);
    assert(pick(&u,495,41)==HIT_AB && pick(&u,565,41)==HIT_COPY);
    assert(pick(&u,627,41)==HIT_MS && pick(&u,691,41)==HIT_DELTA);
    assert(pick(&u,768,41)==HIT_BYPASS);
    assert(pick(&u,833,41)==HIT_SIZE_DOWN && pick(&u,877,41)==HIT_SIZE && pick(&u,921,41)==HIT_SIZE_UP);
    assert(pick(&u,880,497)==HIT_MATCH);
    assert(pick(&u,GX+3,GY+10)==HIT_LOW && pick(&u,GX+GW-3,GY+10)==HIT_HIGH);

    press(&u,ctl[0].x+5+0.75*(CONTROL_W-10),ctl[0].y+29,1,0);
    assert(u.v[P_TAME]==75 && u.drag==0);
    motion(&u,u.dx0+13,u.dy0,0); assert(u.v[P_TAME]==85);
    motion(&u,u.dx0+13,u.dy0,ShiftMask); assert(fabsf(u.v[P_TAME]-86.5f)<0.001f);
    u.drag=HIT_NONE;
    press(&u,94,443,3,0); assert(u.v[P_TAME]==45);
    press(&u,691,41,1,0); assert(u.v[P_DELTA]==1);
    press(&u,691,41,1,0); assert(u.v[P_DELTA]==0);
    press(&u,768,41,1,0); assert(u.v[P_ENABLED]==0);
    press(&u,768,41,1,0); assert(u.v[P_ENABLED]==1);

    u.live=1; u.K=247; u.pin=.8f; u.pout=.6f; u.loud=-1.2f;
    for(int k=0;k<u.K;k++) {u.spec[k]=-60+10*sinf(k*.05f);u.ga[k]=u.gb[k]=sinf(k*.1f);}
    press(&u,880,497,1,0); assert(fabsf(u.v[P_GAIN]-1.2f)<0.001f);
    cairo_surface_t *image=cairo_image_surface_create(CAIRO_FORMAT_RGB24,W,H);
    cairo_t *c=cairo_create(image);
    paint(&u,c,1); assert(cairo_status(c)==CAIRO_STATUS_SUCCESS);
    assert(u.logo && cairo_surface_status(u.logo)==CAIRO_STATUS_SUCCESS);
    assert(cairo_image_surface_get_width(u.logo)==44 && cairo_image_surface_get_height(u.logo)==28);
    paint(&u,c,0); assert(cairo_status(c)==CAIRO_STATUS_SUCCESS);
    cairo_destroy(c); cairo_surface_destroy(image); cairo_surface_destroy(u.logo);
    puts("Argitu UI controls and Cairo renderer: OK");
    return 0;
}
