/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Enrique Hurtado */
/* Host de prueba: motor + interfaz en una ventana X11, alimentado con float32 estereo 48 kHz.
 * uso: uihost bundle audio.f32 segundos [puerto=valor ...]   Imprime cada valor que escribe la interfaz. */
#include <X11/Xlib.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "../src/lv2/core/lv2.h"
#include "../src/lv2/atom/atom.h"
#include "../src/lv2/atom/util.h"
#include "../src/lv2/ui/ui.h"
#include "../src/lv2/urid/urid.h"
#include "../src/argitu.h"
static char *uris[64]; static float ctl[P_COUNT];
static LV2_URID map_(LV2_URID_Map_Handle h, const char *u) { (void)h; int i = 0; for (; uris[i]; i++) if (!strcmp(uris[i], u)) return (LV2_URID)i + 1; uris[i] = strdup(u); return (LV2_URID)i + 1; }
static void wr(LV2UI_Controller c, uint32_t p, uint32_t s, uint32_t f, const void *b) { (void)c; (void)s; if (!f) { ctl[p] = *(const float *)b; printf("puerto %u = %g\n", p, ctl[p]); fflush(stdout); } }
static int rs(LV2UI_Feature_Handle h, int w, int hh) { XResizeWindow(((void **)h)[0], (Window)((void **)h)[1], (unsigned)w, (unsigned)hh); XFlush(((void **)h)[0]); return 0; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + t.tv_nsec * 1e-9; }
int main(int n, char **v) {
    char p[512]; if (n < 4) return 1;
    snprintf(p, 512, "%s/argitu.so", v[1]); void *a = dlopen(p, RTLD_NOW); snprintf(p, 512, "%s/argitu_ui.so", v[1]); void *b = dlopen(p, RTLD_NOW); if (!a || !b) { puts(dlerror()); return 1; }
    const LV2_Descriptor *d = ((const LV2_Descriptor *(*)(uint32_t))dlsym(a, "lv2_descriptor"))(0); const LV2UI_Descriptor *g = ((const LV2UI_Descriptor *(*)(uint32_t))dlsym(b, "lv2ui_descriptor"))(0);
    Display *dp = XOpenDisplay(NULL); Window w = XCreateSimpleWindow(dp, DefaultRootWindow(dp), 0, 0, 960, 560, 0, 0, 0); XMapWindow(dp, w); XSync(dp, 0); void *rh[2] = { dp, (void *)w };
    LV2_URID_Map m = { NULL, map_ }; LV2UI_Resize r = { rh, rs };
    LV2_Feature fm = { LV2_URID__map, &m }, fp = { LV2_UI__parent, (void *)w }, fr = { LV2_UI__resize, &r }; const LV2_Feature *ff[] = { &fm, &fp, &fr, NULL };
    LV2_Handle h = d->instantiate(d, 48000, "", ff); static float io[4][512]; static union { LV2_Atom_Sequence s; char b[16384]; } q;
    float def[P_COUNT] = { [P_RECOVER]=20,[P_TAME]=45,[P_LOW]=20,[P_HIGH]=20000,[P_MIX]=100,[P_ENABLED]=1,[P_DETAIL]=50,[P_SPEED]=50,[P_LINK]=100 }; memcpy(ctl, def, sizeof def);
    for (int i = 4; i < n; i++) { int k; float x; if (sscanf(v[i], "%d=%f", &k, &x) == 2) ctl[k] = x; }
    for (int i = 0; i < 4; i++) d->connect_port(h, (uint32_t)i, io[i]);
    for (int i = 4; i < P_NOTIFY; i++) d->connect_port(h, (uint32_t)i, &ctl[i]);
    d->connect_port(h, P_NOTIFY, &q); d->activate(h);
    LV2UI_Widget wd; LV2UI_Handle u = g->instantiate(g, ARGITU_URI, "", wr, NULL, &wd, ff); if (!u) { puts("sin interfaz"); return 1; }
    const LV2UI_Idle_Interface *id = g->extension_data(LV2_UI__idleInterface);
    for (uint32_t i = 4; i < P_NOTIFY; i++) g->port_event(u, i, 4, 0, &ctl[i]);
    FILE *f = fopen(v[2], "rb"); float buf[1024]; double t0 = now(), end = atof(v[3]), ti = 0; long done = 0, draws = 0; double busy = 0;
    while (now() - t0 < end) {
        while (done < (now() - t0) * 48000 && now() - t0 < end) {
            if (fread(buf, 8, 512, f) < 512) { rewind(f); if (fread(buf, 8, 512, f) < 512) return 1; }
            for (int i = 0; i < 512; i++) { io[0][i] = buf[2*i]; io[1][i] = buf[2*i+1]; }
            q.s.atom.size = sizeof q - sizeof(LV2_Atom); q.s.atom.type = 0; d->run(h, 512); done += 512;
            LV2_ATOM_SEQUENCE_FOREACH(&q.s, e) g->port_event(u, P_NOTIFY, (uint32_t)sizeof(LV2_Atom) + e->body.size, map_(NULL, LV2_ATOM__eventTransfer), &e->body);
        }
        if (now() - ti > .033) { ti = now(); id->idle(u); busy += now() - ti; draws++; }
        usleep(2000);
    }
    printf("dibujo: %.2f ms por cuadro\n", busy / (double)draws * 1e3);
    g->cleanup(u); d->cleanup(h); XCloseDisplay(dp); return 0;
}
