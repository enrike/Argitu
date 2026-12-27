/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Enrique Hurtado */
/* Argitu — Adaptive Spectral EQ - interfaz X11 + Cairo. Todo se dibuja en coordenadas logicas W x H y se escala. */
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#define ShiftMask 1
#define ControlMask 2
#elif defined(__APPLE__)
#import <Cocoa/Cocoa.h>
#define ShiftMask 1
#define ControlMask 2
#else
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <cairo-xlib.h>
#endif
#include <cairo.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "lv2/atom/atom.h"
#include "lv2/ui/ui.h"
#include "lv2/urid/urid.h"
#include "argitu.h"
#include "ixi_logo.h"

#define W 960
#define H 560
#define GX 36.0
#define GY 111.0
#define GW 845.0
#define GH 235.0
#define ZY 370.0
#define ZH 32.0
#define CHART_X 24.0
#define CHART_Y 82.0
#define CHART_W 912.0
#define CHART_H 270.0
#define CONTROL_W 140.0
#define MATCH_X 824.0
#define MATCH_Y 481.0
#define MATCH_W 112.0
#define MATCH_H 32.0
#define GAIN_SPAN 12.0    /* +-dB en la grafica */
#define SPEC_TOP -22.0
#define SPEC_LOW -100.0

typedef struct { int port; const char *name, *help; float min, max, def; int unit; double x, y; } Ctl;   /* unit: 0 %, 1 dB, 2 Hz, 3 interruptor */
static const Ctl ctl[] = {
    { P_TAME,     "Dampen",     "Reduces resonances and areas that stick out. The main cleaning control.", 0, 100, 45, 0, 24, 414 },
    { P_RECOVER,  "Lift",  "Lifts areas that sit below their surroundings, while leaving very quiet content alone.", 0, 100, 20, 0, 182, 414 },
    { P_DETAIL,   "Detail",   "Width of the corrections: 0 = broad and tonal, 100 = surgical.", 0, 100, 50, 0, 340, 414 },
    { P_SPEED,    "Speed",    "Reaction: 0 = almost a static EQ that learns, 100 = chases sibilance and harsh hits.", 0, 100, 50, 0, 498, 414 },
    { P_BIAS,     "Balance",     "Shifts the balance: negative favours Dampen, positive favours Lift.", -100, 100, 0, 0, 24, 471 },
    { P_BRIGHTEN, "Tilt", "Leans the correction towards highs (+) or lows (−). Depends on Dampen and Lift.", -100, 100, 0, 0, 182, 471 },
    { P_BOOST,    "Contour",    "Fixed contour: boosts lows and slightly dips mids (or the reverse).", -6, 6, 0, 1, 340, 471 },
    { P_LINK,     "Stereo link",     "Stereo link: 100 = same curve on both channels, 0 = each channel on its own.", 0, 100, 100, 0, 656, 414 },
    { P_MIX,      "Mix",      "Scales the whole correction without blending in dry signal: no comb filtering.", 0, 100, 100, 0, 498, 471 },
    { P_GAIN,     "Output",   "Output level. Press MATCH to compensate for the loudness change.", -24, 12, 0, 1, 656, 471 },
};
#define NCTL ((int)(sizeof ctl / sizeof *ctl))
static const char *zname[ZONES] = { "SUB", "MUD", "BOX", "HARSH", "SIZZLE" };
static const char *zhelp[ZONES] = {
    "Sub (≈60 Hz): how much Dampen acts on the deep lows. Drag sideways.", "Mud (≈250 Hz): raise to remove mud and boom, lower to protect body.",
    "Box (≈900 Hz): raise to remove boxy or nasal tone.", "Harsh (≈3.2 kHz): raise to tame harsh vocals and guitars.", "Sizzle (≈8.5 kHz): raise to control sibilance and cymbals." };

enum { HIT_NONE = -1, HIT_ZONE = 100, HIT_LOW = 200, HIT_HIGH, HIT_DELTA, HIT_MS, HIT_BYPASS, HIT_AB, HIT_COPY, HIT_MATCH, HIT_SIZE, HIT_SIZE_DOWN, HIT_SIZE_UP, HIT_GRAPH };

typedef struct {
    LV2UI_Write_Function write; LV2UI_Controller con; LV2UI_Resize *resize; LV2UI_Touch *touch;
    LV2_URID ev_transfer, a_vector, a_int;
    double t_request;
    int requested;
#if defined(_WIN32)
    HWND win; void (*poll)(void *); void *poll_context;
#elif defined(__APPLE__)
    NSView *win; NSTimer *timer; double pixel_scale; void (*poll)(void *); void *poll_context;
#else
    Display *dpy; Window win; int vst3; void (*poll)(void *); void *poll_context;
#endif
    cairo_surface_t *surf, *back, *logo; int pw, ph; double sc, ox, oy; int zoom, requested_zoom;
    float v[P_COUNT], slot[P_COUNT]; int slot_b;
    int K; float spec[KMAX], ga[KMAX], gb[KMAX], avg[KMAX]; float loud, pin, pout; int dual, live;
    double t_frame, t_click;
    int hover, drag, last_hit; double mx, my, dy0, dx0; float dv0;
    int dirty, dead;
} Ui;

static double now(void) {
#if defined(_WIN32)
    return GetTickCount64() * .001;
#else
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + t.tv_nsec * 1e-9;
#endif
}
static double clampd(double x, double a, double b) { return x < a ? a : x > b ? b : x; }
static double fx(double hz) { return GX + GW * log(hz / 20) / log(1000); }
static double xf(double x)  { return 20 * pow(1000, clampd((x - GX) / GW, 0, 1)); }
static double gy(double db) { return GY + GH / 2 - clampd(db, -GAIN_SPAN, GAIN_SPAN) / GAIN_SPAN * (GH / 2 - 10); }
static double sy(double db) { return GY + GH - clampd((db - SPEC_LOW) / (SPEC_TOP - SPEC_LOW), 0, 1) * (GH - 12); }
static double zone_edge(int i) { return i <= 0 ? GX : i >= ZONES ? GX + GW : fx(sqrt(zone_hz[i - 1] * zone_hz[i])); }

/* ---- valores ---- */
static void limits(int p, float *lo, float *hi, float *def) {
    for (int i = 0; i < NCTL; i++) if (ctl[i].port == p) { *lo = ctl[i].min; *hi = ctl[i].max; *def = ctl[i].def; return; }
    *lo = -100; *hi = 100; *def = 0;
    if (p == P_LOW || p == P_HIGH) { *lo = 20; *hi = 20000; *def = p == P_LOW ? 20 : 20000; }
    if (p == P_DELTA || p == P_MS || p == P_ENABLED) { *lo = 0; *hi = 1; *def = p == P_ENABLED; }
}
static void set(Ui *u, int p, float v) {
    float lo, hi, def; limits(p, &lo, &hi, &def); v = v < lo ? lo : v > hi ? hi : v;
    if (v == u->v[p]) return;
    u->v[p] = v; u->dirty = 1; if(u->write)u->write(u->con, (uint32_t)p, sizeof(float), 0, &v);
}
static void touch(Ui *u, int p, int on) { if (u->touch && u->touch->touch) u->touch->touch(u->touch->handle, (uint32_t)p, on != 0); }
static int hit_port(int h) {
    if (h >= 0 && h < NCTL) return ctl[h].port;
    if (h >= HIT_ZONE && h < HIT_ZONE + ZONES) return P_SUB + h - HIT_ZONE;
    switch (h) { case HIT_LOW: return P_LOW; case HIT_HIGH: return P_HIGH; case HIT_DELTA: return P_DELTA; case HIT_MS: return P_MS; case HIT_BYPASS: return P_ENABLED; }
    return -1;
}

/* Si el anfitrion destruye su ventana antes que la nuestra, X11 responde con un error que por defecto
 * termina el proceso entero, DAW incluido. Se ignoran solo los errores de nuestra propia conexion. */
#if !defined(_WIN32) && !defined(__APPLE__)
static Display *guarded; static int (*old_handler)(Display *, XErrorEvent *);
static int on_error(Display *d, XErrorEvent *e) { return d == guarded || !old_handler ? 0 : old_handler(d, e); }
static void guard(Display *d)   { guarded = d; old_handler = XSetErrorHandler(on_error); }
static void unguard(Display *d) { XSync(d, False); XSetErrorHandler(old_handler); guarded = NULL; }

#endif

/* ---- dibujo ---- */
typedef struct { double r, g, b; } Rgb;
#define RGB(hex) { ((hex >> 16) & 255) / 255.0, ((hex >> 8) & 255) / 255.0, (hex & 255) / 255.0 }
static const Rgb BG = RGB(0xf3f1e9), PANEL = RGB(0x203b39),
    LINE = RGB(0xc7cec2), DIM = RGB(0x687670), TXT = RGB(0x25332f),
    GRID = RGB(0x49625c), PALE = RGB(0xd5e1d8), REC = RGB(0x7ad4bc),
    ACC = RGB(0x167e70), TAME = RGB(0xe7a461), ORANGE = RGB(0xb86233),
    ZONE_BG = RGB(0xe9ebe2), WHITE = RGB(0xffffff);
#undef RGB
static void col(cairo_t *c, Rgb q, double a) { cairo_set_source_rgba(c, q.r, q.g, q.b, a); }
static void rrect(cairo_t *c, double x, double y, double w, double h, double r) {
    cairo_new_sub_path(c); cairo_arc(c, x + w - r, y + r, r, -M_PI/2, 0); cairo_arc(c, x + w - r, y + h - r, r, 0, M_PI/2);
    cairo_arc(c, x + r, y + h - r, r, M_PI/2, M_PI); cairo_arc(c, x + r, y + r, r, M_PI, 1.5*M_PI); cairo_close_path(c);
}
static double text(cairo_t *c, const char *s, double x, double y, double size, int bold, double align) {   /* align 0 izq, .5 centro, 1 der */
    cairo_select_font_face(c, "sans-serif", CAIRO_FONT_SLANT_NORMAL, bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL); cairo_set_font_size(c, size);
    cairo_text_extents_t e; cairo_text_extents(c, s, &e); cairo_move_to(c, x - align * e.x_advance, y); cairo_show_text(c, s); return e.x_advance;
}
static void fmt_hz(char *b, size_t n, double f) { if (f >= 1000) snprintf(b, n, f >= 9950 ? "%.0f kHz" : "%.1f kHz", f / 1000); else snprintf(b, n, "%.0f Hz", f); }
static void fmt_val(char *b, size_t n, int unit, float v, float lo) {
    if (fabsf(v) < .05f) v = 0;
    if (unit == 1) snprintf(b, n, v == 0 ? "%.1f dB" : "%+.1f dB", v); else if (unit == 2) fmt_hz(b, n, v); else snprintf(b, n, lo < 0 && v != 0 ? "%+.0f %%" : "%.0f %%", v);
}
static void rect(cairo_t *c, double x, double y, double w, double h, Rgb color, double alpha) {
    if (w <= 0 || h <= 0) return;
    cairo_rectangle(c, x,y,w,h); col(c,color,alpha); cairo_fill(c);
}
static void rule(cairo_t *c, double x, double y, double x2, double y2, Rgb color) {
    cairo_set_line_width(c, 1); cairo_move_to(c,x,y); cairo_line_to(c,x2,y2);
    col(c,color,1); cairo_stroke(c);
}
static void button(cairo_t *c, double x, double y, double w, double h, const char *s, int on, Rgb k, int hover) {
    rect(c,x,y,w,h,on?k:hover?ACC:LINE,1);
    if (!on) rect(c,x+1,y+1,w-2,h-2,hover?ZONE_BG:BG,1);
    col(c,on?WHITE:TXT,1); text(c,s,x+w/2,y+h/2+4,11.5,1,.5);
}
static void slider(cairo_t *c, const Ctl *k, float v, int hover, int active) {
    char b[32]; const double x=k->x,y=k->y,w=CONTROL_W;
    const double t=clampd((v-k->min)/(k->max-k->min),0,1);
    const double zero=k->min<0 ? (0-k->min)/(k->max-k->min) : 0;
    const double at=x+5+t*(w-10), center=x+5+zero*(w-10);
    const Rgb q=k->port==P_TAME?ORANGE:ACC;
    col(c,TXT,1); text(c,k->name,x,y+12,12,1,0);
    fmt_val(b,sizeof b,k->unit,v,k->min); text(c,b,x+w,y+12,12,0,1);
    rect(c,x+5,y+29,w-10,2,LINE,1);
    rect(c,fmin(at,center),y+29,fabs(at-center),2,q,1);
    if(k->min<0) rect(c,center-.5,y+26,1,8,DIM,.8);
    rect(c,at-4,y+22,8,16,q,1);
    if (hover||active) rule(c,x,y+43,x+w,y+43,q);
}
static cairo_status_t read_logo(void *ctx,unsigned char *out,unsigned int n) {
    size_t *off=ctx;
    if (*off>sizeof ixi_logo_png || n>sizeof ixi_logo_png-*off) return CAIRO_STATUS_READ_ERROR;
    memcpy(out,ixi_logo_png+*off,n); *off+=n; return CAIRO_STATUS_SUCCESS;
}
static void draw_logo(Ui *u,cairo_t *c) {
    if (!u->logo) {
        size_t off=0;
        u->logo=cairo_image_surface_create_from_png_stream(read_logo,&off);
        if(cairo_surface_status(u->logo)!=CAIRO_STATUS_SUCCESS){cairo_surface_destroy(u->logo);u->logo=NULL;}
    }
    if(u->logo){cairo_set_source_surface(c,u->logo,164,18);cairo_paint(c);}
}

static void curve_path(cairo_t *c, const Ui *u, const float *g) {
    for (int b = 0; b < u->K; b++) { double x = fx(band_hz(b)), y = gy(g[b]); if (b) cairo_line_to(c, x, y); else { cairo_move_to(c, GX, y); cairo_line_to(c, x, y); } }
    cairo_line_to(c, GX + GW, gy(g[u->K - 1]));
}
static void curve_fill(cairo_t *c, const Ui *u, const float *g, int up, Rgb q) {
    cairo_save(c); cairo_rectangle(c, GX, up ? GY : gy(0), GW, GH/2); cairo_clip(c);
    curve_path(c, u, g); cairo_line_to(c, GX + GW, gy(0)); cairo_line_to(c, GX, gy(0)); cairo_close_path(c);
    cairo_pattern_t *p = cairo_pattern_create_linear(0, gy(0), 0, up ? GY : GY + GH);
    cairo_pattern_add_color_stop_rgba(p, 0, q.r, q.g, q.b, .28); cairo_pattern_add_color_stop_rgba(p, .5, q.r, q.g, q.b, .75);
    cairo_set_source(c, p); cairo_fill(c); cairo_pattern_destroy(p); cairo_restore(c);
}

static void draw_graph(Ui *u, cairo_t *c) {
    static const int fr[] = { 30, 50, 100, 200, 500, 1000, 2000, 5000, 10000 }; char b[64];
    cairo_rectangle(c, GX, GY, GW, GH); col(c, PANEL, 1); cairo_fill(c);
    cairo_save(c); cairo_rectangle(c, GX, GY, GW, GH); cairo_clip(c); cairo_set_line_width(c, 1);
    for (unsigned i = 0; i < sizeof fr / sizeof *fr; i++) {
        double x = floor(fx(fr[i])) + .5; cairo_move_to(c, x, GY); cairo_line_to(c, x, GY + GH); col(c, GRID, .75); cairo_stroke(c);
    }
    for (int d = -9; d <= 9; d += 3) {
        double y = floor(gy(d)) + .5; cairo_move_to(c, GX, y); cairo_line_to(c, GX + GW, y); col(c, GRID, d ? .65 : 1); cairo_stroke(c);
    }
    const int on = u->v[P_ENABLED] > .5f;
    if (u->live) {
        /* entrada en relleno, salida en linea */
        cairo_move_to(c, GX, GY + GH);
        for (int k = 0; k < u->K; k++) cairo_line_to(c, k ? fx(band_hz(k)) : GX, sy(u->spec[k]));
        cairo_line_to(c, GX + GW, sy(u->spec[u->K - 1])); cairo_line_to(c, GX + GW, GY + GH); cairo_close_path(c); col(c, GRID, .9); cairo_fill(c);
        for (int k = 0; k < u->K; k++) { double y = sy(u->spec[k] + .5 * (u->ga[k] + u->gb[k])); if (k) cairo_line_to(c, fx(band_hz(k)), y); else cairo_move_to(c, GX, y); }
        cairo_set_line_width(c, 1.1); col(c, REC, .8); cairo_stroke(c);
        curve_fill(c, u, u->ga, 0, TAME); curve_fill(c, u, u->ga, 1, REC);
        curve_path(c, u, u->ga); cairo_set_line_width(c, 1.8); col(c, WHITE, on ? .96 : .35); cairo_stroke(c);
        if (u->dual) { double ds[] = { 5, 4 }; cairo_set_dash(c, ds, 2, 0); curve_path(c, u, u->gb); col(c, TAME, .95); cairo_stroke(c); cairo_set_dash(c, NULL, 0, 0); }
        /* etiquetas en las correcciones que persisten */
        if (on) for (int sign = -1, n = 0; sign <= 1; sign += 2) {
            double used[3] = { -1e9, -1e9, -1e9 }; int max = sign < 0 ? 3 : 1;
            for (n = 0; n < max; n++) {
                int best = -1;
                for (int k = 2; k < u->K - 2; k++) {
                    double x = fx(band_hz(k)); float g = sign * u->avg[k];
                    if (g < .8f || g < sign * u->avg[k-1] || g < sign * u->avg[k+1] || fabs(x - used[0]) < 74 || fabs(x - used[1]) < 74) continue;
                    if (best < 0 || g > sign * u->avg[best]) best = k;
                }
                if (best < 0) break;
                double x = fx(band_hz(best)), y = clampd(gy(sign * fmaxf(sign * u->avg[best], sign * u->ga[best])) - sign * 16 + (sign < 0 ? 4 : 0), GY + 16, GY + GH - 34); used[n] = x; char h[24];
                fmt_hz(h, sizeof h, band_hz(best)); snprintf(b, sizeof b, "%s  %+.1f", h, u->avg[best]); double lx = clampd(x, GX + 50, GX + GW - 50);
                cairo_text_extents_t e; cairo_select_font_face(c, "sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD); cairo_set_font_size(c, 10); cairo_text_extents(c, b, &e);
                cairo_rectangle(c, lx - e.x_advance/2 - 5, y - 11, e.x_advance + 10, 15); col(c, PANEL, .78); cairo_fill(c); col(c, sign < 0 ? TAME : REC, 1); text(c, b, lx, y, 10, 1, .5);
            }
        }
    } else { col(c, PALE, 1); text(c, "Press play to see the analysis", GX + GW/2, GY + GH/2 - 14, 13, 0, .5); }
    /* limites */
    double xl = fx(u->v[P_LOW]), xh = fx(u->v[P_HIGH]); cairo_set_source_rgba(c, .07, .13, .12, .68);
    cairo_rectangle(c, GX, GY, xl - GX, GH); cairo_rectangle(c, xh, GY, GX + GW - xh, GH); cairo_fill(c);
    for (int i = 0; i < 2; i++) {
        double x = i ? xh : xl; int h = u->hover == (i ? HIT_HIGH : HIT_LOW) || u->drag == (i ? HIT_HIGH : HIT_LOW);
        cairo_move_to(c, x, GY); cairo_line_to(c, x, GY + GH); cairo_set_line_width(c, h ? 2.5 : 1.4); col(c, TAME, h ? 1 : .65); cairo_stroke(c);
        cairo_rectangle(c, i ? x - 9 : x, GY + 8, 9, 26); col(c, TAME, h ? 1 : .85); cairo_fill(c);
        if (h) { fmt_hz(b, sizeof b, xf(x)); col(c, TAME, 1); text(c, b, i ? x - 14 : x + 14, GY + 25, 11, 1, i); }
    }
    if (u->hover == HIT_GRAPH && u->drag < 0 && u->live) {
        cairo_move_to(c, u->mx, GY); cairo_line_to(c, u->mx, GY + GH); cairo_set_line_width(c, 1); col(c, PALE, .45); cairo_stroke(c);
        int k = (int)clampd((hz_to_erb(xf(u->mx)) - hz_to_erb(20)) * BANDS_PER_ERB + .5, 0, u->K - 1); char h[24]; fmt_hz(h, sizeof h, xf(u->mx));
        snprintf(b, sizeof b, "%s   now %+.1f dB   average %+.1f dB", h, u->ga[k], u->avg[k]); col(c, WHITE, .96); text(c, b, GX + GW/2, GY + 18, 11, 0, .5);
    }
    if (u->v[P_DELTA] > .5f) { col(c, TAME, 1); text(c, "LISTENING TO THE DIFFERENCE ONLY", GX + GW/2, GY + 38, 12, 1, .5); }
    if (!on) { cairo_rectangle(c, GX, GY, GW, GH); col(c, PANEL, .55); cairo_fill(c); col(c, WHITE, .96); text(c, "BYPASS", GX + GW/2, GY + 60, 18, 1, .5); }
    /* Axis labels sit above the moving spectrum, never underneath its fill. */
    rect(c,GX,GY+GH-16,GW,16,PANEL,.92);
    for(unsigned i=0;i<sizeof fr/sizeof *fr;i++){
        if(fr[i]>=1000)snprintf(b,sizeof b,"%dk",fr[i]/1000);
        else snprintf(b,sizeof b,"%d",fr[i]);
        col(c,PALE,1); text(c,b,fx(fr[i])+4,GY+GH-4,10,0,0);
    }
    for(int d=-9;d<=9;d+=3){
        if(!d)continue;
        snprintf(b,sizeof b,"%+d",d);
        col(c,PALE,.95);text(c,b,GX+12,gy(d)-3,9.5,0,0);
    }
    cairo_restore(c);
    if (u->dual) { const char *n[2] = { u->dual == 2 ? "MID" : "L", u->dual == 2 ? "SIDE" : "R" }; col(c, WHITE, 1); text(c, n[0], GX + GW - 74, GY + 18, 10.5, 1, 1); col(c, TAME, 1); text(c, n[1], GX + GW - 64, GY + 18, 10.5, 1, 0); }
}

/* Con audio en marcha solo cambian la grafica, los medidores y la cifra de sonoridad: se redibuja solo eso. */
static void live_clip(const Ui *u, cairo_t *c) {
    cairo_save(c); cairo_translate(c, u->ox, u->oy); cairo_scale(c, u->sc, u->sc);
    cairo_rectangle(c,CHART_X,CHART_Y,CHART_W,CHART_H);
    cairo_rectangle(c,MATCH_X,440,MATCH_W,32);
    cairo_restore(c); cairo_clip(c);
}
static void paint(Ui *u,cairo_t *c,int all) {
    if (!all) live_clip(u,c);
    col(c,BG,1); cairo_paint(c); cairo_set_antialias(c,CAIRO_ANTIALIAS_DEFAULT);
    cairo_translate(c,u->ox,u->oy); cairo_scale(c,u->sc,u->sc);
    char b[96]; const int hv=u->drag>=0?u->drag:u->hover;
    if (all) {
        col(c,TXT,1); text(c,"Argitu",24,40,32,1,0);
        col(c,DIM,1); text(c,"Adaptive spectral EQ",26,60,12,0,0);
        draw_logo(u,c);
        button(c,466,24,64,34,u->slot_b?"A  [B]":"[A]  B",0,ACC,hv==HIT_AB);
        button(c,536,24,61,34,u->slot_b?"B → A":"A → B",0,ACC,hv==HIT_COPY);
        button(c,603,24,48,34,"M/S",u->v[P_MS]>.5f,ACC,hv==HIT_MS);
        button(c,657,24,68,34,"Delta",u->v[P_DELTA]>.5f,ACC,hv==HIT_DELTA);
        button(c,731,24,75,34,"Bypass",u->v[P_ENABLED]<.5f,ORANGE,hv==HIT_BYPASS);
        button(c,818,24,30,34,"−",0,ACC,hv==HIT_SIZE_DOWN);
        snprintf(b,sizeof b,"%d%%",u->zoom);
        button(c,851,24,52,34,b,0,ACC,hv==HIT_SIZE);
        button(c,906,24,30,34,"+",0,ACC,hv==HIT_SIZE_UP);
        rule(c,24,73,936,73,LINE);
    }
    rect(c,CHART_X,CHART_Y,CHART_W,CHART_H,PANEL,1);
    col(c,WHITE,1); text(c,"Spectrum",36,100,14,1,0);
    rect(c,517,91,10,9,GRID,1); col(c,PALE,1); text(c,"Input",533,100,11,0,0);
    rule(c,590,96,603,96,REC); col(c,PALE,1); text(c,"Processed",609,100,11,0,0);
    rule(c,688,96,701,96,WHITE); col(c,PALE,1); text(c,"Correction",707,100,11,0,0);
    draw_graph(u,c);
    for(int i=0;i<2;i++){
        const double db=20*log10(fmax(i?u->pout:u->pin,1e-6));
        const double t=clampd((db+60)/66,0,1),mx=GX+GW+9+i*19,h=GH-15;
        rect(c,mx,GY,13,h,GRID,.65);
        rect(c,mx+2,GY+h*(1-t),9,h*t,db>0?TAME:i?REC:PALE,1);
        rect(c,mx,GY+h*(6.0/66),13,1,WHITE,.6);
        col(c,PALE,1); text(c,i?"OUT":"IN",mx+6.5,GY+GH,9,1,.5);
    }
    if(all) {
        col(c,TXT,1); text(c,"Zone sensitivity",24,364,12,1,0);
        for(int i=0;i<ZONES;i++){
            const double x0=zone_edge(i)+1.5,x1=zone_edge(i+1)-1.5,w=x1-x0,m=x0+w/2;
            const float v=u->v[P_SUB+i]; const int h=hv==HIT_ZONE+i;
            rect(c,x0,ZY,w,ZH,h?ACC:LINE,1); rect(c,x0+1,ZY+1,w-2,ZH-2,ZONE_BG,1);
            rect(c,v<0?m+v*.01*w/2:m,ZY+1,fabs(v)*.01*w/2,ZH-2,v>0?ORANGE:ACC,.25);
            rect(c,m-.5,ZY+ZH-9,1,8,DIM,.8);
            col(c,TXT,1); text(c,zname[i],x0+9,ZY+20,10.5,1,0);
            snprintf(b,sizeof b,v?"%+.0f":"%.0f",v); text(c,b,x1-9,ZY+20,11,0,1);
        }
        for(int i=0;i<NCTL;i++)slider(c,&ctl[i],u->v[ctl[i].port],hv==i,u->drag==i);
        rule(c,811,413,811,514,LINE);
        col(c,TXT,1); text(c,"Loudness",MATCH_X,427,12,1,0);
        button(c,MATCH_X,MATCH_Y,MATCH_W,MATCH_H,"Match",0,ACC,hv==HIT_MATCH);
    }
    const double lu=round((u->loud+u->v[P_GAIN])*10)/10;
    snprintf(b,sizeof b,lu==0?"0.0 LU":"%+.1f LU",lu);
    col(c,u->live&&fabs(lu)>.3?ACC:TXT,1);
    text(c,u->live?b:"–",MATCH_X+MATCH_W/2,462,20,1,.5);
    if(all) {
        const char *help="Hover over a control for help  /  Right-click to reset  /  Shift for fine adjustment";
        if(hv>=0&&hv<NCTL)help=ctl[hv].help;
        else if(hv>=HIT_ZONE&&hv<HIT_ZONE+ZONES)help=zhelp[hv-HIT_ZONE];
        else switch(hv){
            case HIT_LOW: case HIT_HIGH: help="Processing range: no correction outside these limits.";break;
            case HIT_DELTA:help="Delta: listen only to what is removed or added.";break;
            case HIT_MS:help="Mid/Side: lower Stereo link to give centre and sides separate curves.";break;
            case HIT_BYPASS:help="Smooth bypass with the same delay as the processed signal.";break;
            case HIT_AB:help="Compare two settings.";break;
            case HIT_COPY:help="Copy the current settings to the other slot.";break;
            case HIT_MATCH:help="Adjust Output to offset the measured loudness change.";break;
            case HIT_SIZE_DOWN:case HIT_SIZE_UP:case HIT_SIZE:help="− / + changes size; click percentage to reset to 100%.";break;
            case HIT_GRAPH:help="Orange: reduced spectrum. Green: lifted spectrum. Drag gold edges to limit the range.";break;
        }
        rule(c,24,531,936,531,LINE);
        col(c,hv==HIT_NONE?DIM:TXT,1);text(c,help,24,549,11,0,0);
        col(c,DIM,1);text(c,"v2.0.4",936,549,10,0,1);
    }
}
static void draw(Ui *u,int all) {
#if defined(_WIN32) || defined(__APPLE__)
    if (!u->back) return;
#else
    if (!u->surf || !u->back) return;
#endif
    cairo_t *c=cairo_create(u->back);
    paint(u,c,all);
    cairo_destroy(c); cairo_surface_flush(u->back);
#if defined(_WIN32)
    InvalidateRect(u->win, NULL, FALSE);
#elif defined(__APPLE__)
    [u->win setNeedsDisplay:YES];
#else
    guard(u->dpy); c = cairo_create(u->surf); if (!all) live_clip(u, c);
    cairo_set_operator(c, CAIRO_OPERATOR_SOURCE); cairo_set_source_surface(c, u->back, 0, 0); cairo_paint(c); cairo_destroy(c);
    cairo_surface_flush(u->surf); unguard(u->dpy);
#endif
}

/* ---- raton ---- */
static int in(double x, double y, double a, double b, double w, double h) { return x >= a && x < a + w && y >= b && y < b + h; }
static int pick(const Ui *u, double x, double y) {
    if (y < 73) {
        if (in(x,y,466,24,64,34)) return HIT_AB;
        if (in(x,y,536,24,61,34)) return HIT_COPY;
        if (in(x,y,603,24,48,34)) return HIT_MS;
        if (in(x,y,657,24,68,34)) return HIT_DELTA;
        if (in(x,y,731,24,75,34)) return HIT_BYPASS;
        if (in(x,y,818,24,30,34)) return HIT_SIZE_DOWN;
        if (in(x,y,851,24,52,34)) return HIT_SIZE;
        if (in(x,y,906,24,30,34)) return HIT_SIZE_UP;
        return HIT_NONE;
    }
    if (in(x, y, GX - 2, GY, GW + 4, GH)) {
        double dl = fabs(x - fx(u->v[P_LOW]) - 3), dh = fabs(x - fx(u->v[P_HIGH]) + 3);
        if (fmin(dl, dh) < 9) return dl < dh || (dl == dh && u->v[P_LOW] > 600) ? HIT_LOW : HIT_HIGH;
        return HIT_GRAPH;
    }
    if (in(x, y, GX, ZY, GW, ZH)) for (int i = 0; i < ZONES; i++) if (x < zone_edge(i + 1)) return HIT_ZONE + i;
    if (in(x,y,MATCH_X,MATCH_Y,MATCH_W,MATCH_H)) return HIT_MATCH;
    for (int i = 0; i < NCTL; i++) if (in(x,y,ctl[i].x,ctl[i].y,CONTROL_W,44)) return i;
    return HIT_NONE;
}
static void copy_slot(Ui *u, float *dst, const float *src) { (void)u; memcpy(dst, src, sizeof(float) * P_COUNT); }
static int in_slot(int p) { return p >= P_RECOVER && p <= P_SIZZLE && p != P_DELTA && p != P_LATENCY && p != P_ENABLED; }
#if !defined(_WIN32) && !defined(__APPLE__)
static void set_hints(Ui *u, int w, int h) {
    /* Sin PMinSize a proposito: Ardour fija ese minimo al mostrar la ventana y despues ignora ui:resize. */
    XSizeHints sh = { .flags = PBaseSize | PSize, .base_width = w, .base_height = h, .width = w, .height = h };
    XSetWMNormalHints(u->dpy, u->win, &sh);
}
#endif
static void set_size(Ui *u, int w, int h) {
#if !defined(_WIN32) && !defined(__APPLE__)
    /* A VST3 host owns the outer size; resize its child only in onSize. */
    if (!u->vst3) { guard(u->dpy); set_hints(u, w, h); XResizeWindow(u->dpy, u->win, (unsigned)w, (unsigned)h); unguard(u->dpy); }
#endif
    if (u->resize && u->resize->ui_resize) u->resize->ui_resize(u->resize->handle, w, h);
}

static void zoom_to(Ui *u, int percent) {
    u->requested_zoom = (int)clampd(percent, 75, 200);
    /* If the host refuses to shrink its outer window, shrink the drawing inside it anyway. */
    u->sc = fmin(fmin((double)u->pw / W, (double)u->ph / H), u->requested_zoom * .01);
    u->ox = (u->pw - W * u->sc) / 2; u->oy = (u->ph - H * u->sc) / 2;
    u->zoom = (int)(u->sc * 100 + .5); u->dirty = 1;
    set_size(u, W * u->requested_zoom / 100, H * u->requested_zoom / 100);
}
static void zoom_step(Ui *u, int dir) {
    int z = u->zoom;
    int next = dir > 0 ? (z / 25 + 1) * 25 : ((z + 24) / 25 - 1) * 25;
    zoom_to(u, next);
}

static void press(Ui *u, double x, double y, unsigned button, unsigned mod) {
    const int h = pick(u, x, y), p = hit_port(h); float lo, hi, def; u->dirty = 1;
    if (h == HIT_SIZE || h == HIT_SIZE_DOWN || h == HIT_SIZE_UP) {
        if (button == 4 || button == 5) zoom_step(u, button == 4 ? 1 : -1);
        else if (button == 3 || (button == 1 && h == HIT_SIZE_DOWN)) zoom_step(u, -1);
        else if (button == 1 && h == HIT_SIZE_UP) zoom_step(u, 1);
        else if (button == 1 && h == HIT_SIZE) zoom_to(u, 100);
        return;
    }
    if (p >= 0) limits(p, &lo, &hi, &def);
    if (button == 4 || button == 5) {
        if (p < 0 || p == P_DELTA || p == P_MS || p == P_ENABLED) return;
        const float s = (button == 4 ? 1.f : -1.f) * (mod & ShiftMask ? .2f : 1.f); touch(u, p, 1);
        if (p == P_LOW || p == P_HIGH) set(u, p, u->v[p] * powf(2, s / 12)); else set(u, p, u->v[p] + s * (hi - lo) / 50);
        touch(u, p, 0); return;
    }
    if (button == 3 && p >= 0 && p != P_DELTA && p != P_MS && p != P_ENABLED) {
        touch(u,p,1); set(u,p,def); touch(u,p,0); return;
    }
    if (button != 1) return;
    const double t = now(); const int twice = t - u->t_click < .35 && u->last_hit == h; u->t_click = twice ? 0 : t; u->last_hit = h;
    switch (h) {
        case HIT_NONE: case HIT_GRAPH: return;
        case HIT_DELTA: case HIT_MS: case HIT_BYPASS: touch(u, p, 1); set(u, p, u->v[p] > .5f ? 0 : 1); touch(u, p, 0); return;
        case HIT_AB: { float cur[P_COUNT]; copy_slot(u, cur, u->v); for (int i = 0; i < P_COUNT; i++) if (in_slot(i)) set(u, i, u->slot[i]); copy_slot(u, u->slot, cur); u->slot_b ^= 1; return; }
        case HIT_COPY: copy_slot(u, u->slot, u->v); return;
        case HIT_MATCH: if (u->live) { touch(u, P_GAIN, 1); set(u, P_GAIN, roundf(-u->loud * 10) / 10); touch(u, P_GAIN, 0); } return;
        case HIT_SIZE: case HIT_SIZE_DOWN: case HIT_SIZE_UP: return;
    }
    if (twice || (mod & ControlMask)) { touch(u, p, 1); set(u, p, def); touch(u, p, 0); return; }
    u->drag=h; touch(u,p,1);
    if(h>=0 && h<NCTL && y>=ctl[h].y+20 && !(mod&ShiftMask)){
        const double t=clampd((x-ctl[h].x-5)/(CONTROL_W-10),0,1);
        float val=(float)(lo+t*(hi-lo));
        set(u,p,hi>50?roundf(val):roundf(val*10)/10);
    }
    u->dx0=x;u->dy0=y;u->dv0=u->v[p];
}
static void motion(Ui *u, double x, double y, unsigned mod) {
    u->mx = x; u->my = y;
    if (u->drag < 0) { int h = pick(u, x, y); if (h != u->hover) { u->hover = h; u->dirty = 1; } else if (h == HIT_GRAPH) u->dirty |= 2; return; }
    const int p = hit_port(u->drag); float lo, hi, def; limits(p, &lo, &hi, &def); const double fine = mod & ShiftMask ? .15 : 1; double v;
    if (u->drag == HIT_LOW || u->drag == HIT_HIGH) v = u->dv0 * pow(1000, (x - u->dx0) * fine / GW);
    else if (u->drag >= HIT_ZONE) { int i = u->drag - HIT_ZONE; v = u->dv0 + (x - u->dx0) * fine * 200 / (zone_edge(i + 1) - zone_edge(i)); }
    else v = u->dv0 + (x-u->dx0) * fine * (hi-lo) / (CONTROL_W-10);
    /* El valor sin redondear se guarda aparte: asi los movimientos lentos no se pierden y Mayus se puede pulsar a mitad. */
    v = clampd(v, lo, hi); u->dv0 = (float)v; u->dx0 = x; u->dy0 = y;
    if (u->drag != HIT_LOW && u->drag != HIT_HIGH) {
        const double q = hi > 50 && fine == 1 ? 1 : 10; if (lo < 0 && fabs(v) < (hi - lo) / 100) v = 0;
        v = round(v * q) / q;
    }
    set(u, p, (float)v);
}

static void configure(Ui *u, int w, int h) {
    if (w < 1 || h < 1) return;
#if defined(__APPLE__)
    const double scale = fmax(1.0, [[u->win window] backingScaleFactor]);
    if (w == u->pw && h == u->ph && scale == u->pixel_scale) return;
    u->pixel_scale = scale;
#else
    if (w == u->pw && h == u->ph) return;
#endif
    u->pw = w; u->ph = h;
#if !defined(_WIN32) && !defined(__APPLE__)
    if (u->surf) cairo_xlib_surface_set_size(u->surf, w, h);
#endif
    if (u->back) cairo_surface_destroy(u->back);
#if defined(__APPLE__)
    u->back = cairo_image_surface_create(CAIRO_FORMAT_RGB24, (int)ceil(w * u->pixel_scale), (int)ceil(h * u->pixel_scale));
    cairo_surface_set_device_scale(u->back, u->pixel_scale, u->pixel_scale);
#else
    u->back = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
#endif
    u->sc = fmin((double)w / W, (double)h / H); if (u->requested_zoom > 0) u->sc = fmin(u->sc, u->requested_zoom * .01); u->ox = (w - W * u->sc) / 2; u->oy = (h - H * u->sc) / 2; u->zoom = (int)(u->sc * 100 + .5); u->dirty = 1;
}

static int redraw(Ui *u) {
    if (u->dead) return 1;
    if (u->live && now() - u->t_frame > 1.5) { u->live = 0; u->pin = u->pout = 0; u->dirty = 1; }
    if (u->dirty) { const int all = u->dirty & 1; u->dirty = 0; draw(u, all); }
    return 0;
}
int argitu_ui_visible(void *handle) {
    Ui *u = handle;
    if (!u || u->dead || !u->win) return 0;
#if defined(_WIN32)
    return IsWindowVisible(u->win) && !IsIconic(GetAncestor(u->win, GA_ROOT));
#elif defined(__APPLE__)
    NSWindow *w = [u->win window];
    return w && [w isVisible] && ![w isMiniaturized] && ![u->win isHiddenOrHasHiddenAncestor];
#else
    XWindowAttributes wa;
    guard(u->dpy);
    int ok = XGetWindowAttributes(u->dpy, u->win, &wa);
    unguard(u->dpy);
    return ok && wa.map_state == IsViewable;
#endif
}
#if !defined(_WIN32) && !defined(__APPLE__)
static void request_ui(Ui *u, int active) {
    u->t_request = now();
    if (!u->a_int || !u->ev_transfer || !u->write || (!active && !u->requested)) return;
    LV2_Atom_Int atom = {{sizeof(int32_t), u->a_int}, active ? 1 : 0};
    u->write(u->con, P_UI_REQUEST, sizeof atom, u->ev_transfer, &atom);
    u->requested = active;
}
static int idle(LV2UI_Handle h) {
    Ui *u = h; XEvent e;
    while (XPending(u->dpy)) {
        XNextEvent(u->dpy, &e);
        #define LX(v) ((v) - u->ox) / u->sc
        #define LY(v) ((v) - u->oy) / u->sc
        switch (e.type) {
            case ConfigureNotify: configure(u, e.xconfigure.width, e.xconfigure.height); break;
            case Expose: u->dirty = 1; break;
            case DestroyNotify: if (e.xdestroywindow.window == u->win) u->dead = 1; break;
            case ButtonPress: press(u, LX(e.xbutton.x), LY(e.xbutton.y), e.xbutton.button, e.xbutton.state); break;
            case ButtonRelease: if (e.xbutton.button == 1 && u->drag >= 0) { touch(u, hit_port(u->drag), 0); u->drag = -1; motion(u, LX(e.xbutton.x), LY(e.xbutton.y), e.xbutton.state); u->dirty = 1; } break;
            case MotionNotify: motion(u, LX(e.xmotion.x), LY(e.xmotion.y), e.xmotion.state); break;
            case LeaveNotify: if (u->drag < 0 && u->hover != HIT_NONE) { u->hover = HIT_NONE; u->dirty = 1; } break;
        }
    }
    if (!u->vst3 && (u->dead || now() - u->t_request >= .5)) request_ui(u, argitu_ui_visible(u));
    return redraw(u);
}
#endif

static void receive_frame(Ui *u, const float *f, int K) {
        const double t = now(), dt = clampd(t - u->t_frame, .01, .2); const float ks = (float)(1 - exp(-dt / 1.2)), rel = (float)exp(-dt / .35), kv = (float)(1 - exp(-dt / .09));
        if (!u->live) u->dirty = 1;
        if (!u->live || K != u->K) { memset(u->avg, 0, sizeof u->avg); for (int k = 0; k < K; k++) u->spec[k] = f[F_HEADER + k]; }
        u->K = K; u->live = 1; u->t_frame = t; u->loud = f[F_LOUDNESS]; u->dual = (int)f[F_DUAL];
        u->pin = fmaxf(f[F_PEAK_IN], u->pin * rel); u->pout = fmaxf(f[F_PEAK_OUT], u->pout * rel);
        for (int k = 0; k < K; k++) {
            const float s = f[F_HEADER + k]; u->spec[k] += (s > u->spec[k] ? 1 : kv) * (s - u->spec[k]);
            u->ga[k] = f[F_HEADER + K + k]; u->gb[k] = f[F_HEADER + 2*K + k]; u->avg[k] += ks * (.5f * (u->ga[k] + u->gb[k]) - u->avg[k]);
        }
        u->dirty |= 2;                                             /* 1 = todo, 2 = solo lo que se mueve con el audio */
}

static void port_event(LV2UI_Handle h, uint32_t port, uint32_t size, uint32_t format, const void *buf) {
    Ui *u = h;
    if (format == 0 && size == sizeof(float) && port < P_COUNT) {
        const float v = *(const float *)buf; if (port == P_LOUDNESS || port == P_LATENCY) return;
        if (u->v[port] != v && !(u->drag >= 0 && hit_port(u->drag) == (int)port)) { u->v[port] = v; u->dirty = 1; }
    } else if (format == u->ev_transfer && port == P_NOTIFY) {
        const LV2_Atom *a = buf; if (size < sizeof *a || a->type != u->a_vector || a->size < sizeof(LV2_Atom_Vector_Body) + F_HEADER * sizeof(float) || size < sizeof *a + a->size) return;
        const float *f = (const float *)((const LV2_Atom_Vector *)a + 1); const int K = (int)f[F_BANDS];
        if (K < 8 || K > KMAX || a->size < sizeof(LV2_Atom_Vector_Body) + FRAME_FLOATS((size_t)K) * sizeof(float)) return;
        receive_frame(u, f, K);
    }
}

#if !defined(_WIN32) && !defined(__APPLE__)
static void cleanup(LV2UI_Handle h) {
    Ui *u = h; if (!u) return;
    if (!u->vst3) request_ui(u, 0);
    if (u->drag >= 0) { touch(u, hit_port(u->drag), 0); u->drag = HIT_NONE; }
    guard(u->dpy);
    if (u->back) cairo_surface_destroy(u->back);
    if (u->surf) cairo_surface_destroy(u->surf);
    if (u->logo) cairo_surface_destroy(u->logo);
    if (!u->dead) XDestroyWindow(u->dpy, u->win);
    unguard(u->dpy); XCloseDisplay(u->dpy); free(u);
}

/* The LV2 and VST3 variants use identical X11 children and Cairo surfaces. */
static int x11_create(Ui *u, Window parent, int w, int h) {
    if (!parent || w < 1 || h < 1) return 0;
    XSetWindowAttributes at = { .event_mask = ExposureMask | StructureNotifyMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | LeaveWindowMask, .background_pixmap = None };
    guard(u->dpy);
    u->win = XCreateWindow(u->dpy, parent, 0, 0, (unsigned)w, (unsigned)h, 0, CopyFromParent, InputOutput, CopyFromParent, CWEventMask | CWBackPixmap, &at);
    XWindowAttributes wa;
    if (!XGetWindowAttributes(u->dpy, u->win, &wa)) { unguard(u->dpy); return 0; }
    set_hints(u, w, h);
    XStoreName(u->dpy, u->win, "Argitu — Adaptive Spectral EQ");
    if (u->vst3) {
        /* XEmbed protocol v0; the mapped flag tells the host to show its child. */
        const Atom info = XInternAtom(u->dpy, "_XEMBED_INFO", False);
        const unsigned long values[2] = {0, 1};
        XChangeProperty(u->dpy, u->win, info, info, 32, PropModeReplace,
                        (const unsigned char *)values, 2);
    }
    u->surf = cairo_xlib_surface_create(u->dpy, u->win, wa.visual, w, h);
    if (cairo_surface_status(u->surf) != CAIRO_STATUS_SUCCESS) { unguard(u->dpy); return 0; }
    configure(u, w, h);
    XMapRaised(u->dpy, u->win); unguard(u->dpy);
    u->dirty = 1;
    return u->back && cairo_surface_status(u->back) == CAIRO_STATUS_SUCCESS;
}

static LV2UI_Handle instantiate(const LV2UI_Descriptor *d, const char *uri, const char *path, LV2UI_Write_Function write, LV2UI_Controller con, LV2UI_Widget *widget, const LV2_Feature *const *feat) {
    (void)d; (void)path; if (strcmp(uri, ARGITU_URI)) return NULL;
    Ui *u = calloc(1, sizeof *u); if (!u) return NULL;
    Window parent = 0; LV2_URID_Map *map = NULL; u->write = write; u->con = con;
    for (int i = 0; feat && feat[i]; i++) {
        if (!strcmp(feat[i]->URI, LV2_UI__parent)) parent = (Window)(uintptr_t)feat[i]->data;
        else if (!strcmp(feat[i]->URI, LV2_UI__resize)) u->resize = feat[i]->data;
        else if (!strcmp(feat[i]->URI, LV2_UI__touch)) u->touch = feat[i]->data;
        else if (!strcmp(feat[i]->URI, LV2_URID__map)) map = feat[i]->data;
    }
    if (!map || !(u->dpy = XOpenDisplay(NULL))) { free(u); return NULL; }
    u->ev_transfer = map->map(map->handle, LV2_ATOM__eventTransfer); u->a_vector = map->map(map->handle, LV2_ATOM__Vector); u->a_int = map->map(map->handle, LV2_ATOM__Int);
    for (int p = 0; p < P_COUNT; p++) { float lo, hi; limits(p, &lo, &hi, &u->v[p]); }
    copy_slot(u, u->slot, u->v); u->drag = u->hover = u->last_hit = HIT_NONE;
    const char *dpi = XGetDefault(u->dpy, "Xft", "dpi"); double z = dpi ? clampd(floor(atof(dpi) / 96 * 4 + .5) / 4, 1, 2) : 1;
    const int scr = DefaultScreen(u->dpy); if (W * z > DisplayWidth(u->dpy, scr) * .9 || H * z > DisplayHeight(u->dpy, scr) * .85) z = 1;
    u->requested_zoom = (int)(100 * z + .5);
    const int w = (int)(W * z), hh = (int)(H * z);
    if (!x11_create(u, parent ? parent : DefaultRootWindow(u->dpy), w, hh)) { cleanup(u); return NULL; }
    if (u->resize && u->resize->ui_resize) u->resize->ui_resize(u->resize->handle, w, hh);
    *widget = (LV2UI_Widget)(uintptr_t)u->win; request_ui(u, 1); return u;
}

static const LV2UI_Idle_Interface idle_iface = { idle };
static const void *extension_data(const char *uri) { return strcmp(uri, LV2_UI__idleInterface) ? NULL : &idle_iface; }
static const LV2UI_Descriptor descriptor = { ARGITU_UI_URI, instantiate, cleanup, port_event, extension_data };
LV2_SYMBOL_EXPORT const LV2UI_Descriptor *lv2ui_descriptor(uint32_t i) { return i ? NULL : &descriptor; }

/* Native X11 frontend for the VST3 controller. All calls are on the
 * host's UI thread, including polling from IRunLoop::registerTimer. */
void *argitu_ui_open(void *parent, LV2UI_Write_Function write, LV2UI_Controller con,
    LV2UI_Touch *touch_feature, LV2UI_Resize *resize_feature, int width, int height) {
    if (!parent || width < 1 || height < 1) return NULL;
    Ui *u = calloc(1, sizeof *u); if (!u) return NULL;
    u->dpy = XOpenDisplay(NULL);
    if (!u->dpy) { free(u); return NULL; }
    u->vst3 = 1;
    u->write = write; u->con = con; u->touch = touch_feature; u->resize = resize_feature;
    for (int p = 0; p < P_COUNT; ++p) { float lo, hi; limits(p, &lo, &hi, &u->v[p]); }
    copy_slot(u, u->slot, u->v); u->drag = u->hover = u->last_hit = HIT_NONE;
    if (!x11_create(u, (Window)(uintptr_t)parent, width, height)) { cleanup(u); return NULL; }
    redraw(u); return u;
}
void argitu_ui_close(void *handle) { if (handle) cleanup(handle); }
void argitu_ui_resize(void *handle, int width, int height) {
    Ui *u = handle; if (!u || u->dead || width < 1 || height < 1) return;
    guard(u->dpy); XResizeWindow(u->dpy, u->win, (unsigned)width, (unsigned)height); unguard(u->dpy);
    configure(u, width, height);
}
void argitu_ui_param(void *handle, uint32_t port, float value) {
    if (handle) port_event(handle, port, sizeof value, 0, &value);
}
void argitu_ui_frame(void *handle, const float *frame, uint32_t length) {
    if (!handle || !frame || length < F_HEADER || !isfinite(frame[F_BANDS])) return;
    int k = (int)frame[F_BANDS];
    if (k < 8 || k > KMAX || length < FRAME_FLOATS((unsigned)k)) return;
    receive_frame(handle, frame, k);
}
void argitu_ui_set_poll(void *handle, void (*poll)(void *), void *context) {
    Ui *u = handle; if (u) { u->poll = poll; u->poll_context = context; }
}
void argitu_ui_wheel(void *handle, float distance) {
    Ui *u = handle; if (!u || u->dead || !distance) return;
    Window root, child; int rx, ry, x, y; unsigned state;
    guard(u->dpy);
    Bool present = XQueryPointer(u->dpy, u->win, &root, &child, &rx, &ry, &x, &y, &state);
    unguard(u->dpy);
    if (present && u->sc > 0) press(u, (x-u->ox)/u->sc, (y-u->oy)/u->sc, distance > 0 ? 4 : 5, state);
}
void argitu_ui_tick(void *handle) {
    Ui *u = handle; if (!u || u->dead) return;
    if (u->poll) u->poll(u->poll_context);
    idle(u);
}

#elif defined(_WIN32)

/* Win32 child widget for the VST3 controller, sharing the LV2 drawing and controls. */
static const wchar_t *window_class = L"ixi.Argitu.View.v2";
static HINSTANCE window_module;
static int window_count;
static unsigned modifiers(void) {
    return ((GetKeyState(VK_SHIFT)&0x8000)?ShiftMask:0) | ((GetKeyState(VK_CONTROL)&0x8000)?ControlMask:0);
}
static void release_drag(Ui *u) {
    if(u->drag >= 0) { touch(u, hit_port(u->drag), 0); u->drag=-1; u->dirty=1; }
    if(GetCapture()==u->win)ReleaseCapture();
}
static LRESULT CALLBACK window_proc(HWND win, UINT msg, WPARAM wp, LPARAM lp) {
    Ui *u=(Ui*)GetWindowLongPtrW(win,GWLP_USERDATA);
    if(msg==WM_NCCREATE) {
        u=(Ui*)((CREATESTRUCTW*)lp)->lpCreateParams;
        u->win=win; SetWindowLongPtrW(win,GWLP_USERDATA,(LONG_PTR)u);
    }
    if(!u)return DefWindowProcW(win,msg,wp,lp);
    switch(msg) {
        case WM_SIZE: configure(u,LOWORD(lp),HIWORD(lp)); return 0;
        case WM_TIMER: if(u->poll)u->poll(u->poll_context); redraw(u); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps; HDC dc=BeginPaint(win,&ps);
            if(u->back) {
                cairo_surface_flush(u->back);
                BITMAPINFO bm; memset(&bm,0,sizeof bm);
                bm.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
                bm.bmiHeader.biWidth=u->pw; bm.bmiHeader.biHeight=-u->ph;
                bm.bmiHeader.biPlanes=1; bm.bmiHeader.biBitCount=32; bm.bmiHeader.biCompression=BI_RGB;
                StretchDIBits(dc,0,0,u->pw,u->ph,0,0,u->pw,u->ph,
                    cairo_image_surface_get_data(u->back),&bm,DIB_RGB_COLORS,SRCCOPY);
            }
            EndPaint(win,&ps); return 0;
        }
        case WM_LBUTTONDOWN: case WM_RBUTTONDOWN:
            if(u->sc>0) press(u,(GET_X_LPARAM(lp)-u->ox)/u->sc,(GET_Y_LPARAM(lp)-u->oy)/u->sc,msg==WM_LBUTTONDOWN?1:3,modifiers());
            if(u->drag>=0)SetCapture(win); return 0;
        case WM_LBUTTONUP: case WM_CAPTURECHANGED: release_drag(u); return 0;
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT track={sizeof track,TME_LEAVE,win,0}; TrackMouseEvent(&track);
            if(u->sc>0) motion(u,(GET_X_LPARAM(lp)-u->ox)/u->sc,(GET_Y_LPARAM(lp)-u->oy)/u->sc,modifiers());
            return 0;
        }
        case WM_MOUSELEAVE: if(u->drag<0){u->hover=HIT_NONE; u->dirty=1;} return 0;
        case WM_MOUSEWHEEL: {
            POINT pt={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}; ScreenToClient(win,&pt);
            if(u->sc>0) press(u,(pt.x-u->ox)/u->sc,(pt.y-u->oy)/u->sc,GET_WHEEL_DELTA_WPARAM(wp)>0?4:5,modifiers());
            return 0;
        }
        case WM_DESTROY: KillTimer(win,1);u->dead=1; return 0;
        case WM_NCDESTROY: SetWindowLongPtrW(win,GWLP_USERDATA,0); break;
    }
    return DefWindowProcW(win,msg,wp,lp);
}
void *argitu_ui_open(void *parent, LV2UI_Write_Function write, LV2UI_Controller con, LV2UI_Touch *touch_feature, LV2UI_Resize *resize_feature, int width, int height) {
    Ui *u=calloc(1,sizeof *u); if(!u)return NULL;
    u->write=write;u->con=con;u->touch=touch_feature;u->resize=resize_feature;
    for(int p=0;p<P_COUNT;++p){float lo,hi;limits(p,&lo,&hi,&u->v[p]);}
    copy_slot(u,u->slot,u->v);u->drag=u->hover=u->last_hit=HIT_NONE;
    u->requested_zoom=0;
    if(!window_count){
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,(LPCWSTR)(uintptr_t)window_proc,&window_module);
        WNDCLASSW cls; memset(&cls,0,sizeof cls); cls.lpfnWndProc=window_proc; cls.hInstance=window_module;cls.lpszClassName=window_class; cls.hCursor=LoadCursorW(NULL,IDC_ARROW);
        if(!RegisterClassW(&cls)){free(u);return NULL;}
    }
    HWND win=CreateWindowExW(0,window_class,L"Argitu",WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS,
        0,0,width,height,(HWND)parent,NULL,window_module,u);
    if(!win){if(!window_count)UnregisterClassW(window_class,window_module);free(u);return NULL;}
    ++window_count; configure(u,width,height);u->dirty=1;
    SetTimer(win,1,33,NULL); redraw(u);return u;
}
void argitu_ui_close(void *handle) {
    Ui *u=handle; if(!u)return;
    release_drag(u);
    if(!u->dead)DestroyWindow(u->win);
    if(u->back)cairo_surface_destroy(u->back);
    if(u->logo)cairo_surface_destroy(u->logo);
    free(u);if(--window_count==0)UnregisterClassW(window_class,window_module);
}
void argitu_ui_resize(void *handle,int width,int height) {
    Ui *u=handle;if(u&&!u->dead)SetWindowPos(u->win,NULL,0,0,width,height,SWP_NOZORDER|SWP_NOACTIVATE);
}
void argitu_ui_param(void *handle,uint32_t port,float value) {
    if(handle)port_event(handle,port,sizeof value,0,&value);
}
void argitu_ui_frame(void *handle,const float *frame,uint32_t length) {
    if(!handle||length<F_HEADER||!isfinite(frame[F_BANDS]))return;
    int k=(int)frame[F_BANDS];if(k<8||k>KMAX||length<FRAME_FLOATS((unsigned)k))return;
    receive_frame(handle,frame,k);
}
void argitu_ui_set_poll(void *handle,void (*poll)(void *),void *context) {
    Ui *u=handle;if(u){u->poll=poll;u->poll_context=context;}
}
void argitu_ui_wheel(void *handle,float distance) {
    Ui *u=handle;if(u&&distance!=0)press(u,u->mx,u->my,distance>0?4:5,modifiers());
}
#elif defined(__APPLE__)

/* Cocoa NSView backend. The shared Cairo renderer draws at Retina backing
 * resolution, while controls and host resize requests use logical points. */
static unsigned cocoa_modifiers(NSEvent *event) {
    NSEventModifierFlags f = [event modifierFlags];
    return ((f & NSEventModifierFlagShift) ? ShiftMask : 0) |
           ((f & NSEventModifierFlagControl) ? ControlMask : 0);
}

@interface ArgituNativeViewV2 : NSView {
    Ui *argitu;
    NSTrackingArea *tracking;
}
- (id)initWithFrame:(NSRect)frame engine:(Ui *)engine;
- (void)detachEngine;
- (void)tick:(NSTimer *)timer;
@end

@implementation ArgituNativeViewV2
- (id)initWithFrame:(NSRect)frame engine:(Ui *)engine {
    self = [super initWithFrame:frame];
    if (self) { argitu = engine; tracking = nil; }
    return self;
}
- (BOOL)isFlipped { return YES; }
- (BOOL)isOpaque { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { (void)event; return YES; }
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (tracking) { [self removeTrackingArea:tracking]; [tracking release]; }
    tracking = [[NSTrackingArea alloc] initWithRect:NSZeroRect
        options:NSTrackingMouseEnteredAndExited | NSTrackingMouseMoved |
                NSTrackingActiveAlways | NSTrackingInVisibleRect
        owner:self userInfo:nil];
    [self addTrackingArea:tracking];
}
- (void)dealloc {
    if (tracking) { [self removeTrackingArea:tracking]; [tracking release]; }
    [super dealloc];
}
- (void)setFrameSize:(NSSize)size {
    [super setFrameSize:size];
    if (argitu) configure(argitu, (int)size.width, (int)size.height);
}
- (void)viewDidChangeBackingProperties {
    [super viewDidChangeBackingProperties];
    if (argitu) {
        NSSize size = [self bounds].size;
        configure(argitu, (int)size.width, (int)size.height);
    }
}
- (void)viewDidMoveToWindow {
    [super viewDidMoveToWindow];
    if (argitu) {
        NSSize size = [self bounds].size;
        configure(argitu, (int)size.width, (int)size.height);
    }
}
- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    if (!argitu || !argitu->back) return;
    cairo_surface_t *surface = argitu->back;
    cairo_surface_flush(surface);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) return;
    const int width = cairo_image_surface_get_width(surface);
    const int height = cairo_image_surface_get_height(surface);
    const int stride = cairo_image_surface_get_stride(surface);
    CGDataProviderRef bytes = CGDataProviderCreateWithData(NULL,
        cairo_image_surface_get_data(surface), (size_t)stride * height, NULL);
    CGColorSpaceRef colors = CGColorSpaceCreateDeviceRGB();
    CGImageRef image = bytes && colors ? CGImageCreate(width, height, 8, 32, stride,
        colors, kCGBitmapByteOrder32Little | kCGImageAlphaNoneSkipFirst,
        bytes, NULL, false, kCGRenderingIntentDefault) : NULL;
    if (image) {
        CGContextRef context = [[NSGraphicsContext currentContext] CGContext];
        NSRect bounds = [self bounds];
        CGContextSaveGState(context);
        CGContextTranslateCTM(context, 0, bounds.size.height);
        CGContextScaleCTM(context, 1, -1);
        CGContextDrawImage(context, CGRectMake(0, 0, bounds.size.width, bounds.size.height), image);
        CGContextRestoreGState(context);
        CGImageRelease(image);
    }
    if (colors) CGColorSpaceRelease(colors);
    if (bytes) CGDataProviderRelease(bytes);
}
- (void)tick:(NSTimer *)timer {
    (void)timer;
    if (!argitu) return;
    if (argitu->poll) argitu->poll(argitu->poll_context);
    redraw(argitu);
}
- (NSPoint)logicalPoint:(NSEvent *)event {
    NSPoint pos = [self convertPoint:[event locationInWindow] fromView:nil];
    if (argitu && argitu->sc > 0) {
        pos.x = (pos.x - argitu->ox) / argitu->sc;
        pos.y = (pos.y - argitu->oy) / argitu->sc;
    }
    return pos;
}
- (void)mouseDown:(NSEvent *)event {
    if (!argitu || argitu->sc <= 0) return;
    NSPoint p = [self logicalPoint:event];
    press(argitu, p.x, p.y, 1, cocoa_modifiers(event));
}
- (void)rightMouseDown:(NSEvent *)event {
    if (!argitu || argitu->sc <= 0) return;
    NSPoint p = [self logicalPoint:event];
    press(argitu, p.x, p.y, 3, cocoa_modifiers(event));
}
- (void)mouseMoved:(NSEvent *)event {
    if (!argitu || argitu->sc <= 0) return;
    NSPoint p = [self logicalPoint:event];
    motion(argitu, p.x, p.y, cocoa_modifiers(event));
}
- (void)mouseDragged:(NSEvent *)event { [self mouseMoved:event]; }
- (void)mouseUp:(NSEvent *)event {
    if (!argitu) return;
    if (argitu->drag >= 0) {
        touch(argitu, hit_port(argitu->drag), 0);
        argitu->drag = HIT_NONE;
        [self mouseMoved:event]; argitu->dirty = 1;
    }
}
- (void)mouseExited:(NSEvent *)event {
    (void)event;
    if (argitu && argitu->drag < 0) { argitu->hover = HIT_NONE; argitu->dirty = 1; }
}
- (void)scrollWheel:(NSEvent *)event {
    if (!argitu || argitu->sc <= 0) return;
    double delta = [event scrollingDeltaY];
    if (!delta) return;
    NSPoint p = [self logicalPoint:event];
    press(argitu, p.x, p.y, delta > 0 ? 4 : 5, cocoa_modifiers(event));
}
- (void)detachEngine {
    if (argitu && argitu->drag >= 0) {
        touch(argitu, hit_port(argitu->drag), 0);
        argitu->drag = HIT_NONE;
    }
    argitu = NULL;
}
@end

void *argitu_ui_open(void *parent, LV2UI_Write_Function write, LV2UI_Controller con,
    LV2UI_Touch *touch_feature, LV2UI_Resize *resize_feature, int width, int height) {
    if (!parent || ![NSThread isMainThread]) return NULL;
    Ui *u = calloc(1, sizeof *u); if (!u) return NULL;
    u->write = write; u->con = con; u->touch = touch_feature; u->resize = resize_feature;
    for (int p = 0; p < P_COUNT; ++p) { float lo, hi; limits(p, &lo, &hi, &u->v[p]); }
    copy_slot(u, u->slot, u->v); u->drag = u->hover = u->last_hit = HIT_NONE;
    ArgituNativeViewV2 *view = [[ArgituNativeViewV2 alloc] initWithFrame:NSMakeRect(0,0,width,height) engine:u];
    if (!view) { free(u); return NULL; }
    u->win = view;
    [(NSView *)parent addSubview:view];
    configure(u,width,height);
    u->timer = [[NSTimer timerWithTimeInterval:1.0/30 target:view selector:@selector(tick:)
        userInfo:nil repeats:YES] retain];
    [[NSRunLoop mainRunLoop] addTimer:u->timer forMode:NSRunLoopCommonModes];
    u->dirty = 1; redraw(u); return u;
}
void argitu_ui_close(void *handle) {
    Ui *u = handle; if (!u) return;
    [u->timer invalidate]; [u->timer release];
    [(ArgituNativeViewV2 *)u->win detachEngine];
    [u->win removeFromSuperview]; [u->win release];
    if (u->back) cairo_surface_destroy(u->back);
    if (u->logo) cairo_surface_destroy(u->logo);
    free(u);
}
void argitu_ui_resize(void *handle, int width, int height) {
    Ui *u = handle; if (u) [u->win setFrameSize:NSMakeSize(width,height)];
}
void argitu_ui_param(void *handle, uint32_t port, float value) {
    if (handle) port_event(handle, port, sizeof value, 0, &value);
}
void argitu_ui_frame(void *handle, const float *frame, uint32_t length) {
    if (!handle || length < F_HEADER || !isfinite(frame[F_BANDS])) return;
    int k = (int)frame[F_BANDS];
    if (k < 8 || k > KMAX || length < FRAME_FLOATS((unsigned)k)) return;
    receive_frame(handle, frame, k);
}
void argitu_ui_set_poll(void *handle, void (*poll)(void *), void *context) {
    Ui *u = handle; if (u) { u->poll = poll; u->poll_context = context; }
}
void argitu_ui_wheel(void *handle, float distance) {
    Ui *u = handle; if (u && distance) press(u, u->mx, u->my, distance > 0 ? 4 : 5, 0);
}
#endif
