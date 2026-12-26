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

#define W 960
#define H 560
#define GX 14.0           /* grafica */
#define GY 48.0
#define GW 886.0
#define GH 292.0
#define ZY 344.0          /* zonas */
#define ZH 28.0
#define KY 440.0          /* centro de los mandos */
#define GAIN_SPAN 12.0    /* +-dB en la grafica */
#define SPEC_TOP -22.0
#define SPEC_LOW -100.0

typedef struct { int port; const char *name, *help; float min, max, def; int unit; double x, r; } Ctl;   /* unit: 0 %, 1 dB, 2 Hz, 3 interruptor */
static const Ctl ctl[] = {
    { P_TAME,     "DAMPEN",     "Reduces resonances and areas that stick out. The main cleaning control.", 0, 100, 45, 0, 66, 34 },
    { P_RECOVER,  "LIFT",  "Lifts areas that sit below their surroundings, while leaving very quiet content alone.", 0, 100, 20, 0, 160, 34 },
    { P_DETAIL,   "DETAIL",   "Width of the corrections: 0 = broad and tonal, 100 = surgical.", 0, 100, 50, 0, 262, 23 },
    { P_SPEED,    "SPEED",    "Reaction: 0 = almost a static EQ that learns, 100 = chases sibilance and harsh hits.", 0, 100, 50, 0, 334, 23 },
    { P_BIAS,     "BALANCE",     "Shifts the balance: negative favours Dampen, positive favours Lift.", -100, 100, 0, 0, 430, 23 },
    { P_BRIGHTEN, "TILT", "Leans the correction towards highs (+) or lows (−). Depends on Dampen and Lift.", -100, 100, 0, 0, 502, 23 },
    { P_BOOST,    "CONTOUR",    "Fixed contour: boosts lows and slightly dips mids (or the reverse).", -6, 6, 0, 1, 574, 23 },
    { P_LINK,     "LINK",     "Stereo link: 100 = same curve on both channels, 0 = each channel on its own.", 0, 100, 100, 0, 670, 23 },
    { P_MIX,      "MIX",      "Scales the whole correction without blending in dry signal: no comb filtering.", 0, 100, 100, 0, 742, 23 },
    { P_GAIN,     "OUTPUT",   "Output level. Press MATCH to compensate for the loudness change.", -24, 12, 0, 1, 814, 23 },
};
#define NCTL ((int)(sizeof ctl / sizeof *ctl))
static const char *zname[ZONES] = { "SUB", "MUD", "BOX", "HARSH", "SIZZLE" };
static const char *zhelp[ZONES] = {
    "Sub (≈60 Hz): how much Dampen acts on the deep lows. Drag sideways.", "Mud (≈250 Hz): raise to remove mud and boom, lower to protect body.",
    "Box (≈900 Hz): raise to remove boxy or nasal tone.", "Harsh (≈3.2 kHz): raise to tame harsh vocals and guitars.", "Sizzle (≈8.5 kHz): raise to control sibilance and cymbals." };

enum { HIT_NONE = -1, HIT_ZONE = 100, HIT_LOW = 200, HIT_HIGH, HIT_DELTA, HIT_MS, HIT_BYPASS, HIT_AB, HIT_COPY, HIT_MATCH, HIT_SIZE, HIT_SIZE_DOWN, HIT_SIZE_UP, HIT_GRAPH };

typedef struct {
    LV2UI_Write_Function write; LV2UI_Controller con; LV2UI_Resize *resize; LV2UI_Touch *touch;
    LV2_URID ev_transfer, a_vector;
#if defined(_WIN32)
    HWND win; void (*poll)(void *); void *poll_context;
#elif defined(__APPLE__)
    NSView *win; NSTimer *timer; double pixel_scale; void (*poll)(void *); void *poll_context;
#else
    Display *dpy; Window win;
#endif
    cairo_surface_t *surf, *back; int pw, ph; double sc, ox, oy; int zoom, requested_zoom;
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
    u->v[p] = v; u->dirty = 1; u->write(u->con, (uint32_t)p, sizeof(float), 0, &v);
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
static const Rgb BG = {.078,.090,.110}, PANEL = {.051,.059,.075}, LINE = {.165,.188,.227}, DIM = {.49,.53,.60}, TXT = {.88,.90,.93},
                 TAME = {1,.478,.349}, REC = {.247,.816,.714}, ACC = {.96,.77,.35};
static void col(cairo_t *c, Rgb q, double a) { cairo_set_source_rgba(c, q.r, q.g, q.b, a); }
static void rrect(cairo_t *c, double x, double y, double w, double h, double r) {
    cairo_new_sub_path(c); cairo_arc(c, x + w - r, y + r, r, -M_PI/2, 0); cairo_arc(c, x + w - r, y + h - r, r, 0, M_PI/2);
    cairo_arc(c, x + r, y + h - r, r, M_PI/2, M_PI); cairo_arc(c, x + r, y + r, r, M_PI, 1.5*M_PI); cairo_close_path(c);
}
static double text(cairo_t *c, const char *s, double x, double y, double size, int bold, double align) {   /* align 0 izq, .5 centro, 1 der */
    cairo_select_font_face(c, "Sans", CAIRO_FONT_SLANT_NORMAL, bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL); cairo_set_font_size(c, size);
    cairo_text_extents_t e; cairo_text_extents(c, s, &e); cairo_move_to(c, x - align * e.x_advance, y); cairo_show_text(c, s); return e.x_advance;
}
static void fmt_hz(char *b, size_t n, double f) { if (f >= 1000) snprintf(b, n, f >= 9950 ? "%.0f kHz" : "%.1f kHz", f / 1000); else snprintf(b, n, "%.0f Hz", f); }
static void fmt_val(char *b, size_t n, int unit, float v, float lo) {
    if (fabsf(v) < .05f) v = 0;
    if (unit == 1) snprintf(b, n, v == 0 ? "%.1f dB" : "%+.1f dB", v); else if (unit == 2) fmt_hz(b, n, v); else snprintf(b, n, lo < 0 && v != 0 ? "%+.0f %%" : "%.0f %%", v);
}
static void button(cairo_t *c, double x, double y, double w, double h, const char *s, int on, Rgb k, int hover) {
    rrect(c, x, y, w, h, 5); if (on) col(c, k, .95); else col(c, LINE, hover ? 1 : .6); cairo_fill(c);
    if (on) col(c, PANEL, 1); else col(c, TXT, hover ? 1 : .82);
    text(c, s, x + w/2, y + h/2 + 4, 11, 1, .5);
}
static void knob(cairo_t *c, const Ctl *k, float v, int hover, int active) {
    const double a0 = .75*M_PI, span = 1.5*M_PI, t = (v - k->min) / (k->max - k->min), z = k->min < 0 && k->port != P_GAIN ? .5 : k->port == P_GAIN ? 24.0/36 : 0, r = k->r;
    const Rgb q = k->port == P_TAME ? TAME : k->port == P_RECOVER ? REC : ACC; char b[32];
    cairo_set_line_cap(c, CAIRO_LINE_CAP_ROUND); cairo_set_line_width(c, r > 30 ? 5 : 3.6);
    cairo_new_path(c); cairo_arc(c, k->x, KY, r, a0, a0 + span); col(c, LINE, 1); cairo_stroke(c);
    double p = a0 + span*t, s = a0 + span*z;
    if (fabs(p - s) > .01) { cairo_new_path(c); if (p > s) cairo_arc(c, k->x, KY, r, s, p); else cairo_arc(c, k->x, KY, r, p, s); col(c, q, 1); cairo_stroke(c); }
    cairo_new_path(c); cairo_arc(c, k->x, KY, r - (r > 30 ? 8 : 6), 0, 2*M_PI); cairo_set_source_rgb(c, hover ? .17 : .137, hover ? .195 : .157, hover ? .235 : .19); cairo_fill(c);
    cairo_set_line_width(c, 2.4); cairo_move_to(c, k->x + cos(p)*(r*.38), KY + sin(p)*(r*.38)); cairo_line_to(c, k->x + cos(p)*(r - (r > 30 ? 12 : 9)), KY + sin(p)*(r - (r > 30 ? 12 : 9))); col(c, TXT, 1); cairo_stroke(c);
    col(c, hover || active ? TXT : DIM, 1); text(c, k->name, k->x, KY - 46, 10.5, 1, .5);
    fmt_val(b, sizeof b, k->unit, v, k->min); col(c, TXT, hover || active ? 1 : .85); text(c, b, k->x, KY + 50, 11.5, 0, .5);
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
    rrect(c, GX, GY, GW, GH, 6); col(c, PANEL, 1); cairo_fill(c);
    cairo_save(c); rrect(c, GX, GY, GW, GH, 6); cairo_clip(c); cairo_set_line_width(c, 1);
    for (unsigned i = 0; i < sizeof fr / sizeof *fr; i++) {
        double x = floor(fx(fr[i])) + .5; cairo_move_to(c, x, GY); cairo_line_to(c, x, GY + GH); col(c, LINE, .55); cairo_stroke(c);
        if (fr[i] >= 1000) snprintf(b, sizeof b, "%dk", fr[i] / 1000); else snprintf(b, sizeof b, "%d", fr[i]);
        col(c, DIM, .9); text(c, b, x + 4, GY + GH - 6, 9.5, 0, 0);
    }
    for (int d = -9; d <= 9; d += 3) {
        double y = floor(gy(d)) + .5; cairo_move_to(c, GX, y); cairo_line_to(c, GX + GW, y); col(c, LINE, d ? .45 : 1); cairo_stroke(c);
        if (d) { snprintf(b, sizeof b, "%+d", d); col(c, DIM, .7); text(c, b, GX + 6, y - 3, 9, 0, 0); }
    }
    const int on = u->v[P_ENABLED] > .5f;
    if (u->live) {
        /* entrada en relleno, salida en linea */
        cairo_move_to(c, GX, GY + GH);
        for (int k = 0; k < u->K; k++) cairo_line_to(c, k ? fx(band_hz(k)) : GX, sy(u->spec[k]));
        cairo_line_to(c, GX + GW, sy(u->spec[u->K - 1])); cairo_line_to(c, GX + GW, GY + GH); cairo_close_path(c); cairo_set_source_rgba(c, .42, .50, .62, .26); cairo_fill(c);
        for (int k = 0; k < u->K; k++) { double y = sy(u->spec[k] + .5 * (u->ga[k] + u->gb[k])); if (k) cairo_line_to(c, fx(band_hz(k)), y); else cairo_move_to(c, GX, y); }
        cairo_set_line_width(c, 1.1); cairo_set_source_rgba(c, .66, .74, .86, .8); cairo_stroke(c);
        curve_fill(c, u, u->ga, 0, TAME); curve_fill(c, u, u->ga, 1, REC);
        curve_path(c, u, u->ga); cairo_set_line_width(c, 1.8); col(c, TXT, on ? .95 : .3); cairo_stroke(c);
        if (u->dual) { double ds[] = { 5, 4 }; cairo_set_dash(c, ds, 2, 0); curve_path(c, u, u->gb); col(c, ACC, .95); cairo_stroke(c); cairo_set_dash(c, NULL, 0, 0); }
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
                cairo_text_extents_t e; cairo_select_font_face(c, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD); cairo_set_font_size(c, 10); cairo_text_extents(c, b, &e);
                rrect(c, lx - e.x_advance/2 - 5, y - 11, e.x_advance + 10, 15, 4); col(c, PANEL, .78); cairo_fill(c); col(c, sign < 0 ? TAME : REC, 1); text(c, b, lx, y, 10, 1, .5);
            }
        }
    } else { col(c, DIM, 1); text(c, "Press play to see the analysis", GX + GW/2, GY + GH/2 - 14, 13, 0, .5); }
    /* limites */
    double xl = fx(u->v[P_LOW]), xh = fx(u->v[P_HIGH]); cairo_set_source_rgba(c, .03, .035, .045, .72);
    cairo_rectangle(c, GX, GY, xl - GX, GH); cairo_rectangle(c, xh, GY, GX + GW - xh, GH); cairo_fill(c);
    for (int i = 0; i < 2; i++) {
        double x = i ? xh : xl; int h = u->hover == (i ? HIT_HIGH : HIT_LOW) || u->drag == (i ? HIT_HIGH : HIT_LOW);
        cairo_move_to(c, x, GY); cairo_line_to(c, x, GY + GH); cairo_set_line_width(c, h ? 2.5 : 1.4); col(c, ACC, h ? 1 : .55); cairo_stroke(c);
        rrect(c, i ? x - 9 : x, GY + 8, 9, 26, 2); col(c, ACC, h ? 1 : .7); cairo_fill(c);
        if (h) { fmt_hz(b, sizeof b, xf(x)); col(c, ACC, 1); text(c, b, i ? x - 14 : x + 14, GY + 25, 11, 1, i); }
    }
    if (u->hover == HIT_GRAPH && u->drag < 0 && u->live) {
        cairo_move_to(c, u->mx, GY); cairo_line_to(c, u->mx, GY + GH); cairo_set_line_width(c, 1); col(c, TXT, .25); cairo_stroke(c);
        int k = (int)clampd((hz_to_erb(xf(u->mx)) - hz_to_erb(20)) * BANDS_PER_ERB + .5, 0, u->K - 1); char h[24]; fmt_hz(h, sizeof h, xf(u->mx));
        snprintf(b, sizeof b, "%s   now %+.1f dB   average %+.1f dB", h, u->ga[k], u->avg[k]); col(c, TXT, .9); text(c, b, GX + GW/2, GY + 18, 11, 0, .5);
    }
    if (u->v[P_DELTA] > .5f) { col(c, ACC, 1); text(c, "LISTENING TO THE DIFFERENCE ONLY", GX + GW/2, GY + 38, 12, 1, .5); }
    if (!on) { rrect(c, GX, GY, GW, GH, 6); col(c, PANEL, .55); cairo_fill(c); col(c, TXT, .9); text(c, "BYPASS", GX + GW/2, GY + 60, 18, 1, .5); }
    cairo_restore(c);
    if (u->dual) { const char *n[2] = { u->dual == 2 ? "MID" : "L", u->dual == 2 ? "SIDE" : "R" }; col(c, TXT, 1); text(c, n[0], GX + GW - 74, GY + 18, 10.5, 1, 1); col(c, ACC, 1); text(c, n[1], GX + GW - 64, GY + 18, 10.5, 1, 0); }
}

/* Con audio en marcha solo cambian la grafica, los medidores y la cifra de sonoridad: se redibuja solo eso. */
static void live_clip(const Ui *u, cairo_t *c) {
    cairo_save(c); cairo_translate(c, u->ox, u->oy); cairo_scale(c, u->sc, u->sc);
    cairo_rectangle(c, GX - 2, GY - 2, W - GX, GH + 4); cairo_rectangle(c, 856, KY - 28, 92, 26); cairo_restore(c); cairo_clip(c);
}
static void draw(Ui *u, int all) {
    #if defined(_WIN32) || defined(__APPLE__)
    if (!u->back) return;
#else
    if (!u->surf || !u->back) return;
#endif
    cairo_t *c = cairo_create(u->back); if (!all) live_clip(u, c);
    col(c, BG, 1); cairo_paint(c); cairo_set_antialias(c, CAIRO_ANTIALIAS_FAST);
    cairo_translate(c, u->ox, u->oy); cairo_scale(c, u->sc, u->sc); char b[96];
    const int hv = u->drag >= 0 ? u->drag : u->hover;
    if (all) {
    double x = 16; col(c, TXT, 1); x += text(c, "ARGITU", x, 31, 19, 1, 0) + 14; col(c, DIM, 1); text(c, "spectral cleaner", x, 30, 11.5, 0, 0);
    button(c, 522, 12, 58, 25, u->slot_b ? "A  [B]" : "[A]  B", 0, ACC, hv == HIT_AB); button(c, 586, 12, 58, 25, u->slot_b ? "B → A" : "A → B", 0, ACC, hv == HIT_COPY);
    button(c, 660, 12, 48, 25, "M/S", u->v[P_MS] > .5f, ACC, hv == HIT_MS); button(c, 714, 12, 62, 25, "DELTA", u->v[P_DELTA] > .5f, ACC, hv == HIT_DELTA);
    button(c, 782, 12, 74, 25, "BYPASS", u->v[P_ENABLED] < .5f, TAME, hv == HIT_BYPASS); button(c, 862, 12, 21, 25, "-", 0, ACC, hv == HIT_SIZE_DOWN); snprintf(b, sizeof b, "%d%%", u->zoom); button(c, 885, 12, 42, 25, b, 0, ACC, hv == HIT_SIZE); button(c, 929, 12, 21, 25, "+", 0, ACC, hv == HIT_SIZE_UP);
    }
    draw_graph(u, c);
    /* medidores de pico */
    for (int i = 0; i < 2; i++) {
        double db = 20 * log10(fmax(i ? u->pout : u->pin, 1e-6)), t = clampd((db + 60) / 66, 0, 1), mx = GX + GW + 9 + i * 18, h = GH - 14;
        rrect(c, mx, GY, 13, h, 3); col(c, PANEL, 1); cairo_fill(c); cairo_rectangle(c, mx + 1.5, GY + h * (1 - t), 10, h * t); if (db > 0) col(c, TAME, 1); else if (i) col(c, REC, .85); else col(c, DIM, .8); cairo_fill(c);
        cairo_rectangle(c, mx, GY + h * (6.0/66), 13, 1); col(c, TXT, .5); cairo_fill(c); col(c, DIM, 1); text(c, i ? "OUT" : "IN", mx + 6.5, GY + GH, 8.5, 1, .5);
    }
    /* zonas */
    if (all) for (int i = 0; i < ZONES; i++) {
        double x0 = zone_edge(i) + 1.5, x1 = zone_edge(i + 1) - 1.5, w = x1 - x0, m = x0 + w/2; float v = u->v[P_SUB + i]; int h = hv == HIT_ZONE + i;
        cairo_save(c); rrect(c, x0, ZY, w, ZH, 4); cairo_clip(c); col(c, PANEL, 1); cairo_paint(c);
        cairo_rectangle(c, v < 0 ? m + v*.01*w/2 : m, ZY, fabs(v)*.01*w/2, ZH); col(c, v > 0 ? TAME : DIM, v > 0 ? .55 : .35); cairo_fill(c);
        cairo_rectangle(c, m - .5, ZY, 1, ZH); col(c, LINE, 1); cairo_fill(c); cairo_restore(c);
        if (h) { rrect(c, x0 + .5, ZY + .5, w - 1, ZH - 1, 4); cairo_set_line_width(c, 1); col(c, TAME, .8); cairo_stroke(c); }
        col(c, h ? TXT : DIM, 1); text(c, zname[i], x0 + 9, ZY + 18, 10.5, 1, 0); snprintf(b, sizeof b, v ? "%+.0f" : "%.0f", v); col(c, TXT, v || h ? 1 : .5); text(c, b, x1 - 8, ZY + 18, 10.5, 0, 1);
    }
    if (all) for (int i = 0; i < NCTL; i++) knob(c, &ctl[i], u->v[ctl[i].port], hv == i, u->drag == i);
    static const double sep[] = { 212, 382, 622 }; cairo_set_line_width(c, 1);
    if (all) for (int i = 0; i < 3; i++) { cairo_move_to(c, sep[i] + .5, KY - 44); cairo_line_to(c, sep[i] + .5, KY + 46); col(c, LINE, .8); cairo_stroke(c); }
    const double lu = round((u->loud + u->v[P_GAIN]) * 10) / 10; snprintf(b, sizeof b, lu == 0 ? "0.0 LU" : "%+.1f LU", lu);
    col(c, u->live && fabs(lu) > .3 ? ACC : TXT, 1); text(c, u->live ? b : "–", 902, KY - 10, 14, 1, .5);
    if (all) {
    col(c, DIM, 1); text(c, "LOUDNESS", 902, KY - 46, 10.5, 1, .5); button(c, 866, KY + 6, 72, 25, "MATCH", 0, REC, hv == HIT_MATCH);
    /* ayuda */
    const char *help = "Hover over a control to see what it does.   Double-click: reset.   Shift: fine adjust.   Wheel: step.";
    if (hv >= 0 && hv < NCTL) help = ctl[hv].help; else if (hv >= HIT_ZONE && hv < HIT_ZONE + ZONES) help = zhelp[hv - HIT_ZONE];
    else switch (hv) {
        case HIT_LOW: case HIT_HIGH: help = "Processing range. No correction is applied outside these limits."; break;
        case HIT_DELTA: help = "Delta: hear only what is removed and added. If you hear the whole song there, it is too much."; break;
        case HIT_MS: help = "Mid/Side: analyses centre and sides. Lower LINK to give each its own curve."; break;
        case HIT_BYPASS: help = "Smooth bypass, with the same delay as the processed signal."; break;
        case HIT_AB: help = "Switches between two settings to compare them."; break; case HIT_COPY: help = "Copies the current settings to the other slot."; break;
        case HIT_MATCH: help = "Sets OUTPUT to offset the measured loudness change, so you compare at equal volume."; break;
        case HIT_SIZE_DOWN: case HIT_SIZE_UP: case HIT_SIZE: help = "Window size: - / + to resize; click percentage to reset to 100%; mouse wheel also works."; break; case HIT_GRAPH: help = "Orange: what is reduced. Green: what is lifted. Drag the yellow edges to limit the range."; break;
    }
    cairo_rectangle(c, 0, H - 32, W, 32); col(c, PANEL, 1); cairo_fill(c); col(c, hv == HIT_NONE ? DIM : TXT, .95); text(c, help, 16, H - 12, 11.5, 0, 0);
    }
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
    if (y < 44) {
        if (in(x, y, 522, 12, 58, 25)) return HIT_AB;
        if (in(x, y, 586, 12, 58, 25)) return HIT_COPY;
        if (in(x, y, 660, 12, 48, 25)) return HIT_MS;
        if (in(x, y, 714, 12, 62, 25)) return HIT_DELTA;
        if (in(x, y, 782, 12, 74, 25)) return HIT_BYPASS;
        if (in(x, y, 862, 12, 21, 25)) return HIT_SIZE_DOWN;
        if (in(x, y, 885, 12, 42, 25)) return HIT_SIZE;
        if (in(x, y, 929, 12, 21, 25)) return HIT_SIZE_UP;
        return HIT_NONE;
    }
    if (in(x, y, GX - 2, GY, GW + 4, GH)) {
        double dl = fabs(x - fx(u->v[P_LOW]) - 3), dh = fabs(x - fx(u->v[P_HIGH]) + 3);
        if (fmin(dl, dh) < 9) return dl < dh || (dl == dh && u->v[P_LOW] > 600) ? HIT_LOW : HIT_HIGH;
        return HIT_GRAPH;
    }
    if (in(x, y, GX, ZY, GW, ZH)) for (int i = 0; i < ZONES; i++) if (x < zone_edge(i + 1)) return HIT_ZONE + i;
    if (in(x, y, 866, KY + 6, 72, 25)) return HIT_MATCH;
    for (int i = 0; i < NCTL; i++) if (fabs(x - ctl[i].x) < (ctl[i].r > 30 ? 44 : 34) && y > KY - 58 && y < KY + 56) return i;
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
    guard(u->dpy); set_hints(u, w, h); XResizeWindow(u->dpy, u->win, (unsigned)w, (unsigned)h); unguard(u->dpy);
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
    u->drag = h; u->dx0 = x; u->dy0 = y; u->dv0 = u->v[p]; touch(u, p, 1);
}
static void motion(Ui *u, double x, double y, unsigned mod) {
    u->mx = x; u->my = y;
    if (u->drag < 0) { int h = pick(u, x, y); if (h != u->hover) { u->hover = h; u->dirty = 1; } else if (h == HIT_GRAPH) u->dirty |= 2; return; }
    const int p = hit_port(u->drag); float lo, hi, def; limits(p, &lo, &hi, &def); const double fine = mod & ShiftMask ? .15 : 1; double v;
    if (u->drag == HIT_LOW || u->drag == HIT_HIGH) v = u->dv0 * pow(1000, (x - u->dx0) * fine / GW);
    else if (u->drag >= HIT_ZONE) { int i = u->drag - HIT_ZONE; v = u->dv0 + (x - u->dx0) * fine * 200 / (zone_edge(i + 1) - zone_edge(i)); }
    else v = u->dv0 + (u->dy0 - y + (x - u->dx0) * .5) * fine * (hi - lo) / 180;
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
#if !defined(_WIN32) && !defined(__APPLE__)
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
    Ui *u = h; guard(u->dpy);
    if (u->back) cairo_surface_destroy(u->back);
    if (u->surf) cairo_surface_destroy(u->surf);
    if (!u->dead) XDestroyWindow(u->dpy, u->win);
    unguard(u->dpy); XCloseDisplay(u->dpy); free(u);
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
    u->ev_transfer = map->map(map->handle, LV2_ATOM__eventTransfer); u->a_vector = map->map(map->handle, LV2_ATOM__Vector);
    for (int p = 0; p < P_COUNT; p++) { float lo, hi; limits(p, &lo, &hi, &u->v[p]); }
    copy_slot(u, u->slot, u->v); u->drag = u->hover = u->last_hit = HIT_NONE;
    const char *dpi = XGetDefault(u->dpy, "Xft", "dpi"); double z = dpi ? clampd(floor(atof(dpi) / 96 * 4 + .5) / 4, 1, 2) : 1;
    const int scr = DefaultScreen(u->dpy); if (W * z > DisplayWidth(u->dpy, scr) * .9 || H * z > DisplayHeight(u->dpy, scr) * .85) z = 1;
    u->requested_zoom = (int)(100 * z + .5);
    const int w = (int)(W * z), hh = (int)(H * z);
    XSetWindowAttributes at = { .event_mask = ExposureMask | StructureNotifyMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | LeaveWindowMask, .background_pixmap = None };
    u->win = XCreateWindow(u->dpy, parent ? parent : DefaultRootWindow(u->dpy), 0, 0, (unsigned)w, (unsigned)hh, 0, CopyFromParent, InputOutput, CopyFromParent, CWEventMask | CWBackPixmap, &at);
    XWindowAttributes wa; XGetWindowAttributes(u->dpy, u->win, &wa);
    set_hints(u, w, hh); XStoreName(u->dpy, u->win, "Argitu — Adaptive Spectral EQ");
    u->surf = cairo_xlib_surface_create(u->dpy, u->win, wa.visual, w, hh); configure(u, w, hh);
    if (u->resize && u->resize->ui_resize) u->resize->ui_resize(u->resize->handle, w, hh);
    XMapRaised(u->dpy, u->win); XFlush(u->dpy); u->dirty = 1; *widget = (LV2UI_Widget)(uintptr_t)u->win; return u;
}

static const LV2UI_Idle_Interface idle_iface = { idle };
static const void *extension_data(const char *uri) { return strcmp(uri, LV2_UI__idleInterface) ? NULL : &idle_iface; }
static const LV2UI_Descriptor descriptor = { ARGITU_UI_URI, instantiate, cleanup, port_event, extension_data };
LV2_SYMBOL_EXPORT const LV2UI_Descriptor *lv2ui_descriptor(uint32_t i) { return i ? NULL : &descriptor; }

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
