/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Enrique Hurtado */
/* Argitu — Adaptive Spectral EQ - motor.
 *
 *  entrada --+--> 3 FFT (4096/2048/1024) --> bandas ERB --> detector --> curva en dB
 *            |                                                             |
 *            +--> retardo --> bloques de 512 --(convolucion exacta)-- FIR de fase minima --> salida
 *
 * Los tamanos son para 44,1/48 kHz; se doblan a 88,2/96 y se cuadruplican a 176,4/192. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#if defined(__SSE2__) || defined(_M_X64)
#include <xmmintrin.h>
#include <pmmintrin.h>
#endif
#include "lv2/core/lv2.h"
#include "lv2/atom/atom.h"
#include "lv2/urid/urid.h"
#include "argitu.h"
#include "fft.h"

#define DB2LN 0.11512925465f
#define NRES 3

typedef struct {              /* pesos dispersos: potencia de bin -> banda */
    int first[KMAX], count[KMAX], start[KMAX];
    float *w;
} BandMap;

typedef struct {              /* memoria del detector, una por canal */
    float pow[KMAX], mem[KMAX], hole[KMAX], gain[KMAX], ln[KMAX], age;
} Detector;

typedef struct {
    float *port[P_COUNT];
    LV2_Atom_Sequence *notify;
    const LV2_Atom_Sequence *ui_request;
    LV2_URID u_float, u_vector, u_sequence, u_int;
    uint32_t ui_lease;
    float rate;
    int m, hop, block, nf, latency, K;

    /* tablas */
    Fft fft_filter, fft_res[NRES];
    int res_n[NRES], res_back[NRES];
    float *res_win[NRES], *block_win, *lifter, *bin_frac;
    int *bin_band;
    BandMap map[NRES];
    float hz[KMAX], kw[KMAX], tilt[KMAX], bass[KMAX], slow_lo[KMAX], zone_w[KMAX];
    int zone_i[KMAX];
    float fade_top[KMAX];

    /* estado */
    float *ring[2]; int ring_n, wpos, fill;
    float *ola[2], *outq[2];
    float *re, *im, *hr[2], *hi[2];
    float Pband[2][KMAX];
    Detector det[2];
    float sm[P_COUNT]; int primed;
    float fade, out_gain, loud_in, loud_out, loudness;
    float peak_in, peak_out, ui_clock;
    int dual, ms, delta, flat;             /* decididos en la etapa 0, validos todo el salto */
    float frame[FRAME_FLOATS(KMAX)]; int frame_ready;
} Aire;

static inline float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static inline float smoothstep(float a, float b, float x) { x = clampf((x - a) / (b - a), 0, 1); return x * x * (3 - 2 * x); }
static inline float todb(float p) { return 10.f * log10f(p); }
static inline float knee(float x, float w) {          /* 0 por debajo de -w, x por encima de +w */
    return x <= -w ? 0 : x >= w ? x : (x + w) * (x + w) / (4 * w);
}

/* ---- exp(a+jb) vectorizable; b se reduce a la mitad y se dobla el angulo (|b| < pi) ---- */
static void cexp_block(const float *restrict a, const float *restrict b, float *restrict r, float *restrict i, int n) {
    for (int k = 0; k < n; k++) {
        float x = a[k] * 0.125f, h = b[k] * 0.5f, h2 = h * h;
        float e = 1 + x*(1 + x*(.5f + x*(1.f/6 + x*(1.f/24 + x*(1.f/120 + x*(1.f/720))))));
        e *= e; e *= e; e *= e;
        float s = h*(1 + h2*(-1.f/6 + h2*(1.f/120 + h2*(-1.f/5040 + h2*(1.f/362880 - h2*(1.f/39916800))))));
        float c = 1 + h2*(-.5f + h2*(1.f/24 + h2*(-1.f/720 + h2*(1.f/40320 + h2*(-1.f/3628800 + h2*(1.f/479001600))))));
        r[k] = e * (1 - 2 * s * s); i[k] = e * 2 * s * c;
    }
}

/* ---- construccion de tablas ---- */
static double tri_weight(double e, double centre) { double d = fabs(e - centre) * BANDS_PER_ERB; return d < 1 ? 1 - d : 0; }

static int build_map(Aire *a, int r) {
    BandMap *map = &a->map[r];
    const int n = a->res_n[r], half = n / 2;
    const double bw = a->rate / n, e0 = hz_to_erb(20.0);
    float *tmp = calloc((size_t)half + 2, sizeof(float)), *all = NULL; size_t used = 0, cap = 0;
    if (!tmp) return 0;
    double norm = 0; for (int i = 0; i < n; i++) norm += (double)a->res_win[r][i] * a->res_win[r][i];
    norm = 2.0 / (n * norm);
    for (int b = 0; b < a->K; b++) {
        const double f = band_hz(b), l = log2(f);
        /* reparto entre resoluciones: larga < 500 Hz < media < 2,5 kHz < corta */
        double x1 = smoothstep((float)log2(380), (float)log2(660), (float)l), x2 = smoothstep((float)log2(1900), (float)log2(3300), (float)l);
        double share = r == 0 ? 1 - x1 : r == 1 ? x1 * (1 - x2) : x2;
        map->start[b] = (int)used; map->count[b] = 0; map->first[b] = 0;
        if (share <= 0) continue;
        double fl = band_hz(b - 1), fh = band_hz(b + 1), step = (fh - fl) / 128; int lo = half, hi = 0;
        memset(tmp, 0, sizeof(float) * ((size_t)half + 2));
        for (int s = 0; s < 128; s++) {
            double fs = fl + (s + .5) * step, w = tri_weight(hz_to_erb(fs), e0 + (double)b / BANDS_PER_ERB) * step / bw, p = fs / bw;
            int k = (int)p; if (k < 1) { k = 1; p = 1; } if (k >= half) break;
            tmp[k] += (float)(w * (1 - (p - k))); tmp[k + 1] += (float)(w * (p - k));
            if (k < lo) lo = k;
            if (k + 1 > hi) hi = k + 1;
        }
        if (hi < lo) continue;
        int c = hi - lo + 1;
        if (used + (size_t)c > cap) { cap = (used + (size_t)c) * 2; float *q = realloc(all, cap * sizeof(float)); if (!q) { free(all); free(tmp); return 0; } all = q; }
        for (int k = 0; k < c; k++) all[used + (size_t)k] = (float)(tmp[lo + k] * share * norm);
        map->first[b] = lo; map->count[b] = c; used += (size_t)c;
    }
    /* At very low sample rates a resolution can have no audible bands. */
    free(tmp); map->w = all; return 1;
}

static double k_weight_db(double f) {                  /* ponderacion K (BS.1770) en forma analogica */
    double hp = f*f / (f*f + 38.0*38.0), s = f / 1500.0, A = pow(10, 4.0 / 20);
    return 20 * log10(hp) + 10 * log10((1 + A*A*s*s*s*s) / (1 + s*s*s*s));
}

static void cleanup(LV2_Handle h) {
    Aire *a = h; if (!a) return;
    fft_free(&a->fft_filter);
    for (int r = 0; r < NRES; r++) { fft_free(&a->fft_res[r]); free(a->res_win[r]); free(a->map[r].w); }
    for (int c = 0; c < 2; c++) { free(a->ring[c]); free(a->ola[c]); free(a->outq[c]); free(a->hr[c]); free(a->hi[c]); }
    free(a->block_win); free(a->lifter); free(a->bin_frac); free(a->bin_band); free(a->re); free(a->im);
    free(a);
}

static LV2_Handle instantiate(const LV2_Descriptor *d, double rate, const char *path, const LV2_Feature *const *feat) {
    (void)d; (void)path;
    /* Accept unusual host probe rates too; FFT sizes remain bounded. */
    if (!(rate >= 1000 && rate <= 2000000)) return NULL;
    Aire *a = calloc(1, sizeof *a); if (!a) return NULL;
    for (int i = 0; feat && feat[i]; i++)
        if (!strcmp(feat[i]->URI, LV2_URID__map)) {
            LV2_URID_Map *map = feat[i]->data;
            a->u_float = map->map(map->handle, LV2_ATOM__Float);
            a->u_vector = map->map(map->handle, LV2_ATOM__Vector);
            a->u_sequence = map->map(map->handle, LV2_ATOM__Sequence);
            a->u_int = map->map(map->handle, LV2_ATOM__Int);
        }
    a->rate = (float)rate;
    a->m = rate < 72000 ? 1 : rate < 144000 ? 2 : rate < 288000 ? 4 : 8;
    a->hop = 256 * a->m; a->block = 512 * a->m; a->nf = 4096 * a->m; a->latency = 2048 * a->m;
    a->ring_n = 8192 * a->m;
    /* final de cada ventana de analisis respecto a "ahora"; medios y agudos miran ~10 ms por delante del audio */
    const int base[NRES] = { 4096, 2048, 1024 }, back[NRES] = { 0, 64, 576 };
    const double top = fmin(20000.0, rate * 0.45);
    a->K = (int)((hz_to_erb(top) - hz_to_erb(20.0)) * BANDS_PER_ERB) + 1; if (a->K > KMAX) a->K = KMAX;

    int ok = fft_init(&a->fft_filter, a->nf);
    const size_t half = (size_t)a->nf / 2;
#define NEW(p, n) ok &= ((p) = calloc((size_t)(n), sizeof *(p))) != NULL
    NEW(a->re, a->nf); NEW(a->im, a->nf); NEW(a->block_win, a->block); NEW(a->lifter, half + 1);
    NEW(a->bin_frac, half + 1); NEW(a->bin_band, half + 1);
    for (int c = 0; c < 2; c++) {
        NEW(a->ring[c], a->ring_n); NEW(a->ola[c], a->nf); NEW(a->outq[c], a->hop); NEW(a->hr[c], half + 1); NEW(a->hi[c], half + 1);
    }
    for (int r = 0; r < NRES && ok; r++) {
        a->res_n[r] = base[r] * a->m; a->res_back[r] = back[r] * a->m;
        ok &= fft_init(&a->fft_res[r], a->res_n[r]); NEW(a->res_win[r], a->res_n[r]); if (!ok) break;
        for (int i = 0; i < a->res_n[r]; i++) a->res_win[r][i] = (float)(.5 - .5 * cos(2 * M_PI * (i + .5) / a->res_n[r]));
        ok &= build_map(a, r);
    }
    if (!ok) { cleanup(a); return NULL; }

    for (int i = 0; i < a->block; i++) { double s = sin(M_PI * (i + .5) / a->block); a->block_win[i] = (float)(s * s); }
    /* La respuesta al impulso debe caber en nf - block: el cepstro se desvanece antes. */
    const int span = a->nf - a->block;
    for (size_t i = 0; i <= half; i++) {
        double x = (double)i / (.5 * span), w = x >= 1 ? 0 : .5 + .5 * cos(M_PI * x);
        a->lifter[i] = (float)(w * (i == 0 || i == half ? 1 : 2) / a->nf);
    }
    const double e0 = hz_to_erb(20.0);
    for (size_t i = 0; i <= half; i++) {
        double b = (hz_to_erb((double)i * rate / a->nf) - e0) * BANDS_PER_ERB; b = b < 0 ? 0 : b;
        int k = (int)b; if (k > a->K - 1) k = a->K - 1;
        a->bin_band[i] = k; a->bin_frac[i] = k == a->K - 1 ? 0.f : (float)(b - k);
    }
    for (int b = 0; b < a->K; b++) {
        double f = band_hz(b), l = log2(f);
        a->hz[b] = (float)f; a->kw[b] = (float)pow(10, k_weight_db(f) / 10);
        a->tilt[b] = (float)tanh(log(f / 1000) * .6);
        a->bass[b] = (float)(1.18 / (1 + pow(f / 130, 2)) - .18 * exp(-pow(log2(f / 700) / 1.6, 2)));
        a->slow_lo[b] = (float)(1 / (1 + pow(f / 350, 1.1)));          /* 1 en graves, 0 en agudos */
        int z = 0; while (z < ZONES - 2 && f > zone_hz[z + 1]) z++;
        double x = (l - log2(zone_hz[z])) / (log2(zone_hz[z + 1]) - log2(zone_hz[z])); x = fmin(1, fmax(0, x));
        a->zone_i[b] = z; a->zone_w[b] = (float)(.5 - .5 * cos(M_PI * x));
    }
    return a;
}

static void reset_state(Aire *a) {
    for (int c = 0; c < 2; c++) {
        memset(a->ring[c], 0, sizeof(float) * (size_t)a->ring_n); memset(a->ola[c], 0, sizeof(float) * (size_t)a->nf);
        memset(a->outq[c], 0, sizeof(float) * (size_t)a->hop);
    }
    memset(a->det, 0, sizeof a->det); memset(a->Pband, 0, sizeof a->Pband);
    a->wpos = a->fill = a->primed = a->frame_ready = a->dual = 0;
    a->loud_in = a->loud_out = a->loudness = a->peak_in = a->peak_out = a->ui_clock = 0;
}
static void activate(LV2_Handle h) { reset_state(h); }

static void connect_port(LV2_Handle h, uint32_t i, void *p) {
    Aire *a = h;
    if (i == P_NOTIFY) a->notify = p;
    else if (i == P_UI_REQUEST) a->ui_request = p;
    else if (i < P_COUNT) a->port[i] = p;
}

/* ---- parametros ---- */
static const float range[P_COUNT][3] = {      /* min, max, defecto si el host no conecta el puerto */
    [P_RECOVER] = {0,100,0}, [P_TAME] = {0,100,0}, [P_BIAS] = {-100,100,0}, [P_BRIGHTEN] = {-100,100,0}, [P_BOOST] = {-6,6,0},
    [P_LOW] = {20,20000,20}, [P_HIGH] = {20,20000,20000}, [P_MIX] = {0,100,100}, [P_GAIN] = {-24,12,0}, [P_DELTA] = {0,1,0},
    [P_ENABLED] = {0,1,1}, [P_DETAIL] = {0,100,50}, [P_SPEED] = {0,100,50}, [P_LINK] = {0,100,100}, [P_MS] = {0,1,0},
    [P_SUB] = {-100,100,0}, [P_MUD] = {-100,100,0}, [P_BOX] = {-100,100,0}, [P_HARSH] = {-100,100,0}, [P_SIZZLE] = {-100,100,0},
};
static float param(const Aire *a, int p) {
    float v = a->port[p] ? *a->port[p] : range[p][2];
    return v >= range[p][0] ? (v <= range[p][1] ? v : range[p][1]) : (v < range[p][0] ? range[p][0] : range[p][2]);  /* NaN -> defecto */
}

/* ---- analisis ---- */
static void analyse(Aire *a, int ms) {
    memset(a->Pband, 0, sizeof a->Pband);
    for (int r = 0; r < NRES; r++) {
        const int n = a->res_n[r], mask = a->ring_n - 1, from = a->wpos - a->res_back[r] - n + 2 * a->ring_n;
        float *re = a->re, *im = a->im; const float *w = a->res_win[r];
        for (int i = 0; i < n; i++) { int j = (from + i) & mask; re[i] = a->ring[0][j] * w[i]; im[i] = a->ring[1][j] * w[i]; }
        if (ms) for (int i = 0; i < n; i++) { float l = re[i], s = im[i]; re[i] = (l + s) * .70710678f; im[i] = (l - s) * .70710678f; }
        fft_run(&a->fft_res[r], re, im);
        const BandMap *map = &a->map[r];
        for (int b = 0; b < a->K; b++) {
            const int k0 = map->first[b], c = map->count[b];
            if (!c) continue;
            const float *q = map->w + map->start[b]; float pa = 0, pb = 0;
            for (int i = 0; i < c; i++) {      /* dos senales reales en una FFT compleja */
                int k = k0 + i, j = n - k;
                float ar = re[k] + re[j], ai = im[k] - im[j], br = im[k] + im[j], bi = re[j] - re[k];
                pa += q[i] * (ar*ar + ai*ai); pb += q[i] * (br*br + bi*bi);
            }
            a->Pband[0][b] += .25f * pa; a->Pband[1][b] += .25f * pb;
        }
    }
}

/* Regresion lineal local ponderada (nucleo triangular = doble media movil): envolvente de referencia
 * que respeta la pendiente natural del espectro y no se sesga en los extremos. */
static void local_fit(const float *y, const float *w, float *out, int K, int hw) {
    static const int M = 5;
    double s[5][KMAX], c[KMAX + 1];
    for (int i = 0; i < K; i++) {
        double x = i - K / 2;
        s[0][i] = w[i]; s[1][i] = w[i] * x; s[2][i] = w[i] * x * x; s[3][i] = (double)w[i] * y[i]; s[4][i] = (double)w[i] * y[i] * x;
    }
    for (int q = 0; q < M; q++)
        for (int pass = 0; pass < 2; pass++) {
            c[0] = 0; for (int i = 0; i < K; i++) c[i + 1] = c[i] + s[q][i];
            for (int i = 0; i < K; i++) { int l = i - hw < 0 ? 0 : i - hw, h = i + hw + 1 > K ? K : i + hw + 1; s[q][i] = c[h] - c[l]; }
        }
    for (int i = 0; i < K; i++) {
        double s0 = s[0][i] + 1e-9, mx = s[1][i] / s0, my = s[3][i] / s0, var = s[2][i] / s0 - mx * mx, cov = s[4][i] / s0 - mx * my;
        out[i] = (float)(my + cov / (var + .08 * hw * hw + 1e-6) * (i - K / 2 - mx));
    }
}

/* Cierre morfologico: tapa los valles mas estrechos que 2*r bandas (los que hay entre armonicos)
 * y deja intactos los huecos anchos, que son los que Recover debe ver. */
static void closing(const float *x, float *out, int K, int r) {
    float t[KMAX];
    for (int b = 0; b < K; b++) { int l = b - r < 0 ? 0 : b - r, h = b + r >= K ? K - 1 : b + r; float m = x[l]; for (int j = l + 1; j <= h; j++) m = fmaxf(m, x[j]); t[b] = m; }
    for (int b = 0; b < K; b++) { int l = b - r < 0 ? 0 : b - r, h = b + r >= K ? K - 1 : b + r; float m = t[l]; for (int j = l + 1; j <= h; j++) m = fminf(m, t[j]); out[b] = m; }
}

static void excitation(const float *pow, float *E, int K, float db_per_erb) {
    const float q = powf(10, -db_per_erb / (10 * BANDS_PER_ERB)), norm = (1 - q) / (1 + q); float up = 0, down = 0;
    for (int b = 0; b < K; b++) { up = up * q + pow[b]; E[b] = up; }
    for (int b = K - 1; b >= 0; b--) { E[b] = (E[b] + down) * norm; down = (down + pow[b]) * q; }
}

/* ---- detector: potencia por bandas -> ganancia en dB ---- */
static void detect(Aire *a, Detector *d, const float *P, float dt) {
    const int K = a->K; const float *s = a->sm;
    const float tame = s[P_TAME] * .01f, rec = s[P_RECOVER] * .01f, detail = s[P_DETAIL] * .01f, speed = s[P_SPEED] * .01f;
    const float pace = exp2f((.5f - speed) * 4);                  /* x4 lento ... x0,25 rapido */
    float E[KMAX], L[KMAX], ref[KMAX], w[KMAX], w2[KMAX], pres[KMAX], tgt[KMAX], total = 0;

    for (int b = 0; b < K; b++) {
        float tau = pace * (.024f + .110f * a->slow_lo[b]);
        d->pow[b] += (1 - expf(-dt / tau)) * (P[b] - d->pow[b]);
        if (!(d->pow[b] > 1e-20f)) d->pow[b] = 1e-20f;            /* tambien recupera de NaN */
        total += d->pow[b] * a->kw[b];
    }
    /* Excitacion: cada banda se reparte sobre sus vecinas con la pendiente de un filtro auditivo. */
    excitation(d->pow, E, K, 3.1f * exp2f(detail * 3));

    const float tdb = todb(total + 1e-12f), alive = smoothstep(-85, -65, tdb);
    for (int b = 0; b < K; b++) {
        L[b] = todb(E[b] + total * 1e-10f + 1e-14f);
        float r = todb(d->pow[b] * a->kw[b] + 1e-20f) - tdb;
        pres[b] = smoothstep(-82, -60, r);                        /* contenido audible frente al total */
        w[b] = .003f + pres[b];
    }
    const int hw = (int)(26 - 17 * detail + .5f);
    local_fit(L, w, ref, K, hw);
    for (int it = 0; it < 2; it++) {                              /* los picos no deben arrastrar su propia referencia */
        for (int b = 0; b < K; b++) { float x = L[b] - ref[b]; x = x > 0 ? x * .5f : x * .3f; w2[b] = w[b] / (1 + x * x); }
        local_fit(L, w2, ref, K, hw);
    }
    float dens[KMAX], cs[KMAX + 1]; cs[0] = 0;                    /* espectro ralo (un instrumento solo): menos confianza */
    for (int b = 0; b < K; b++) cs[b + 1] = cs[b] + pres[b];
    for (int b = 0; b < K; b++) { int l = b - hw < 0 ? 0 : b - hw, h = b + hw + 1 > K ? K : b + hw + 1; dens[b] = smoothstep(.15f, .75f, (cs[h] - cs[l]) / (h - l)); }

    /* Recover mira otra envolvente: resolucion fina, valles entre armonicos tapados y referencia mas ancha. */
    float C[KMAX], top[KMAX];
    excitation(d->pow, E, K, 28);
    for (int b = 0; b < K; b++) E[b] = todb(E[b] + total * 1e-10f + 1e-14f);
    closing(E, C, K, 7);
    local_fit(C, w, top, K, 24);
    for (int it = 0; it < 2; it++) {
        for (int b = 0; b < K; b++) { float x = C[b] - top[b]; x = x > 0 ? x * .25f : x * .6f; w2[b] = w[b] / (1 + x * x); }
        local_fit(C, w2, top, K, 24);
    }

    /* Junto a un precipicio (corte de un codec, final del registro) no hay nada que recuperar. */
    float solid[KMAX];
    for (int b = 0; b < K; b++) { int l = b - 9 < 0 ? 0 : b - 9, h = b + 9 >= K ? K - 1 : b + 9; float m = 1; for (int j = l; j <= h; j++) m = fminf(m, pres[j]); solid[b] = m; }

    d->age = fminf(d->age + dt * alive * .5f, 60);
    const float tau_mem = 3.3f * sqrtf(pace), k_mem = 1 - expf(-dt / fminf(tau_mem, .08f + d->age));
    const float reactive = .15f + .05f * speed + .8f * speed * speed;
    for (int b = 0; b < K; b++) {
        float dev = clampf(L[b] - ref[b], -24, 24) * dens[b];
        const float gap = clampf(top[b] - C[b], -24, 24) * dens[b];
        d->mem[b] += k_mem * alive * pres[b] * (dev - d->mem[b]);
        d->hole[b] += k_mem * alive * pres[b] * (gap - d->hole[b]);
        const float z = s[P_SUB + a->zone_i[b]] * (1 - a->zone_w[b]) + s[P_SUB + 1 + a->zone_i[b]] * a->zone_w[b];
        const float sens = z < 0 ? 1 + z * .01f : 1 + z * .012f;
        const float bias = s[P_BIAS] * .01f, lean = 4 * s[P_BRIGHTEN] * .01f * a->tilt[b];     /* dB hacia Recover (+) o Tame (-) */
        const float fixed = d->mem[b] - lean, burst = dev - d->mem[b], thr = 2.5f + 3 * a->slow_lo[b] - 1.2f * fmaxf(z, 0) * .01f;
        const float hole = d->hole[b] + lean, dip = gap - d->hole[b];
        const float react = fminf(1.2f, reactive + .004f * fmaxf(z, 0));
        /* Lo que siempre sobresale se corrige de forma estable; lo momentaneo solo si destaca de verdad. */
        float cut = knee(fixed - 1.1f - .8f * bias + .006f * fmaxf(z, 0), 1) + react * knee(burst + fminf(fixed, 0) - thr, 1.5f);
        float lift = knee(hole - 1.2f + .6f * bias, 1) + .6f * reactive * knee(dip + fminf(hole, 0) - thr - 1, 1.5f);
        lift /= 1 + powf(lift / 9, 3);                            /* un hueco muy hondo no es algo oculto: es que no hay nada */
        float g = -tame * (1 - .6f * bias) * sens * cut * smoothstep(-75, -55, todb(d->pow[b] * a->kw[b] + 1e-20f) - tdb) + 1.7f * rec * (1 + .6f * bias) * lift * solid[b];
        tgt[b] = g * alive;
    }
    /* Limites de actuacion con transicion de 1/3 de octava, Boost y suavizado temporal. */
    const float lo = log2f(s[P_LOW]), hi = log2f(s[P_HIGH]);
    float prev = tgt[0];
    for (int b = 0; b < K; b++) {                                 /* suaviza en frecuencia */
        float cur = tgt[b], nxt = b + 1 < K ? tgt[b + 1] : cur; tgt[b] = .25f * prev + .5f * cur + .25f * nxt; prev = cur;
    }
    for (int b = 0; b < K; b++) {
        const float lf = log2f(a->hz[b]);
        float edge = 1;
        if (s[P_LOW] > 20.5f) edge *= smoothstep(lo - .17f, lo + .17f, lf);
        if (s[P_HIGH] < 19900) edge *= 1 - smoothstep(hi - .17f, hi + .17f, lf);
        if (hi <= lo) edge = 0;
        const float g = edge * (15 * tanhf(tgt[b] / 15) + s[P_BOOST] * a->bass[b]);
        const float att = pace * (.008f + .030f * a->slow_lo[b]), rel = pace * (.070f + .130f * a->slow_lo[b]);
        d->gain[b] += (1 - expf(-dt / (fabsf(g) > fabsf(d->gain[b]) ? att : rel))) * (g - d->gain[b]);
        if (!(fabsf(d->gain[b]) < 40)) d->gain[b] = 0;
    }
}

/* ---- curvas -> respuesta de fase minima (cepstro); los dos canales caben en una FFT ---- */
static void design(Aire *a, int dual) {
    const int n = a->nf, half = n / 2; const size_t rest = (size_t)n - (size_t)half - 1; float *re = a->re, *im = a->im;
    const float *la = a->det[0].ln, *lb = a->det[dual].ln;
    for (int k = 0; k <= half; k++) {
        const int b = a->bin_band[k], b1 = b + 1 < a->K ? b + 1 : b; const float t = a->bin_frac[k];
        re[k] = la[b] + t * (la[b1] - la[b]); im[k] = lb[b] + t * (lb[b1] - lb[b]);
    }
    const int k20 = (int)(a->hz[a->K - 1] * n / a->rate);          /* por encima de la ultima banda vuelve a 0 dB */
    for (int k = k20 + 1; k <= half; k++) { float g = 1 - smoothstep(0, .25f * k20, (float)(k - k20)); re[k] *= g; im[k] *= g; }
    for (int k = 1; k < half; k++) { re[n - k] = re[k]; im[n - k] = im[k]; }
    fft_run(&a->fft_filter, im, re);
    for (int k = 0; k <= half; k++) { re[k] *= a->lifter[k]; im[k] *= a->lifter[k]; }
    memset(re + half + 1, 0, sizeof(float) * rest); memset(im + half + 1, 0, sizeof(float) * rest);
    fft_run(&a->fft_filter, re, im);
    float *ar = a->hr[0], *ai = a->hi[0], *br = a->hr[1], *bi = a->hi[1];
    for (int k = 0; k <= half; k++) {
        int j = (n - k) & (n - 1); float x = re[k], y = im[k], u = re[j], v = im[j];
        ar[k] = .5f * (x + u); ai[k] = .5f * (y - v); br[k] = .5f * (y + v); bi[k] = .5f * (u - x);
    }
    float *t0 = re, *t1 = im;
    cexp_block(ar, ai, t0, t1, half + 1); memcpy(ar, t0, sizeof(float) * (size_t)(half + 1)); memcpy(ai, t1, sizeof(float) * (size_t)(half + 1));
    if (dual) { cexp_block(br, bi, t0, t1, half + 1); memcpy(br, t0, sizeof(float) * (size_t)(half + 1)); memcpy(bi, t1, sizeof(float) * (size_t)(half + 1)); }
    else { memcpy(br, ar, sizeof(float) * (size_t)(half + 1)); memcpy(bi, ai, sizeof(float) * (size_t)(half + 1)); }
}

/* ---- El trabajo de cada salto se reparte en cuatro etapas, una por cuarto de salto, para no
 *      concentrar la carga en un solo bloque cuando el anfitrion usa buffers pequenos. ---- */
static void stage_analyse(Aire *a) {
    const float dt = a->hop / a->rate, ks = a->primed ? 1 - expf(-dt / .03f) : 1;
    for (int p = P_RECOVER; p < P_LOUDNESS; p++) if (p != P_LATENCY) {
        float v = param(a, p);
        if (p == P_LOW || p == P_HIGH) a->sm[p] = a->primed ? a->sm[p] * powf(v / a->sm[p], ks) : v;
        else a->sm[p] += a->primed ? ks * (v - a->sm[p]) : v - a->sm[p];
    }
    const int on = param(a, P_ENABLED) > .5f;
    a->delta = param(a, P_DELTA) > .5f; a->ms = param(a, P_MS) > .5f;
    if (!a->primed) a->fade = (float)on;
    a->fade = clampf(a->fade + (on ? dt : -dt) / .04f, 0, 1);
    a->primed = 1;

    analyse(a, a->ms);
}

static void stage_detect(Aire *a) {
    const int K = a->K; const float dt = a->hop / a->rate;
    const float cross = a->sm[P_LINK] * .01f; const int dual = cross < .9995f;
    float P[2][KMAX];
    for (int b = 0; b < K; b++) { float x = a->Pband[0][b], y = a->Pband[1][b]; P[0][b] = x + cross * y; P[1][b] = y + cross * x; }
    if (dual && !a->dual) a->det[1] = a->det[0];
    a->dual = dual;
    detect(a, &a->det[0], P[0], dt);
    if (dual) detect(a, &a->det[1], P[1], dt);

    /* Mix se aplica a la curva, no sumando senal seca: asi la fase nunca produce filtro de peine. */
    const float mix = a->sm[P_MIX] * .01f; a->flat = 1; float in = 0, out = 0;
    for (int c = 0; c <= dual; c++) for (int b = 0; b < K; b++) {
        float g = 1 + mix * a->fade * (expf(DB2LN * a->det[c].gain[b]) - 1);
        a->det[c].ln[b] = fabsf(g - 1) < 1e-6f ? 0 : logf(g);
        if (a->det[c].ln[b] != 0) a->flat = 0;
        const float e = (dual ? a->Pband[c][b] : a->Pband[0][b] + a->Pband[1][b]) * a->kw[b]; in += e; out += e * g * g;
    }
    /* Cambio de sonoridad K a largo plazo; las partes en silencio no cuentan. */
    if (in > 1e-7f && in > a->loud_in * .01f) { float k = 1 - expf(-dt / 6); if (a->loud_in <= 0) k = 1; a->loud_in += k * (in - a->loud_in); a->loud_out += k * (out - a->loud_out); }
    a->loudness = a->loud_in > 0 && a->loud_out > 0 ? todb(a->loud_out / a->loud_in) : 0;
    if (!isfinite(a->loudness)) a->loud_in = a->loud_out = a->loudness = 0;
}

static void stage_filter(Aire *a) {
    const int K = a->K, n = a->nf, half = n / 2, hop = a->hop, block = a->block, mask = a->ring_n - 1;
    const int dual = a->dual, ms = a->ms, delta = a->delta, flat = a->flat; const float dt = hop / a->rate;

    /* Audio retardado, en bloques Hann al 50 %: suman exactamente uno. */
    float *re = a->re, *im = a->im; const int from = a->wpos - (a->latency - block) - block + 2 * a->ring_n;
    if (flat && !(delta && a->fade > 0)) {
        for (int c = 0; c < 2; c++) for (int i = 0; i < block; i++) a->ola[c][i] += a->block_win[i] * a->ring[c][(from + i) & mask];
    } else if (!flat) {
        for (int i = 0; i < block; i++) { int j = (from + i) & mask; re[i] = a->ring[0][j] * a->block_win[i]; im[i] = a->ring[1][j] * a->block_win[i]; }
        memset(re + block, 0, sizeof(float) * (size_t)(n - block)); memset(im + block, 0, sizeof(float) * (size_t)(n - block));
        if (ms) for (int i = 0; i < block; i++) { float l = re[i], r = im[i]; re[i] = (l + r) * .70710678f; im[i] = (l - r) * .70710678f; }
        fft_run(&a->fft_filter, re, im);
        const float dry = delta ? a->fade : 0, sc = 1.f / n;
        float *restrict har = a->hr[0], *restrict hai = a->hi[0], *restrict hbr = a->hr[1], *restrict hbi = a->hi[1];
        for (int k = 0; k <= half; k++) {
            const int j = (n - k) & (n - 1);
            const float x = re[k], y = im[k], u = re[j], v = im[j], hr = har[k] - dry, gr = hbr[k] - dry;
            const float Ar = .5f*(x+u), Ai = .5f*(y-v), Br = .5f*(y+v), Bi = .5f*(u-x);
            const float Yr = Ar*hr - Ai*hai[k], Yi = Ar*hai[k] + Ai*hr, Zr = Br*gr - Bi*hbi[k], Zi = Br*hbi[k] + Bi*gr;
            re[k] = sc*(Yr - Zi); im[k] = sc*(Yi + Zr); re[j] = sc*(Yr + Zi); im[j] = sc*(Zr - Yi);
        }
        fft_run(&a->fft_filter, im, re);
        if (ms) for (int i = 0; i < n; i++) { float l = re[i], r = im[i]; re[i] = (l + r) * .70710678f; im[i] = (l - r) * .70710678f; }
        for (int i = 0; i < n; i++) { a->ola[0][i] += re[i]; a->ola[1][i] += im[i]; }
    }
    for (int c = 0; c < 2; c++) {
        memcpy(a->outq[c], a->ola[c], sizeof(float) * (size_t)hop);
        memmove(a->ola[c], a->ola[c] + hop, sizeof(float) * (size_t)(n - hop));
        memset(a->ola[c] + n - hop, 0, sizeof(float) * (size_t)hop);
    }
    if (a->ui_lease && (a->ui_clock += dt) >= .033f && !a->frame_ready) {
        float *f = a->frame; a->ui_clock = 0; a->frame_ready = 1;
        f[F_BANDS] = (float)K; f[F_LOUDNESS] = a->loudness; f[F_PEAK_IN] = a->peak_in; f[F_PEAK_OUT] = a->peak_out; f[F_DUAL] = (float)(dual ? 1 + ms : 0);
        a->peak_in = a->peak_out = 0;
        for (int b = 0; b < K; b++) {
            f[F_HEADER + b] = todb((dual ? a->det[0].pow[b] + a->det[1].pow[b] : a->det[0].pow[b]) + 1e-14f);
            f[F_HEADER + K + b] = a->det[0].ln[b] / DB2LN; f[F_HEADER + 2*K + b] = a->det[dual].ln[b] / DB2LN;
        }
    }
}

static void send_frame(Aire *a) {
    LV2_Atom_Sequence *seq = a->notify; const uint32_t cap = seq->atom.size;
    const uint32_t body = (uint32_t)(sizeof(LV2_Atom_Vector_Body) + FRAME_FLOATS(a->K) * sizeof(float));
    seq->atom.type = a->u_sequence; seq->atom.size = sizeof(LV2_Atom_Sequence_Body); seq->body.unit = 0; seq->body.pad = 0;
    const uint32_t need = (uint32_t)sizeof(LV2_Atom_Event) + ((body + 7u) & ~7u);
    if (!a->frame_ready || cap < sizeof(LV2_Atom_Sequence_Body) + need) return;
    LV2_Atom_Event *ev = (LV2_Atom_Event *)(seq + 1);
    ev->time.frames = 0; ev->body.type = a->u_vector; ev->body.size = body;
    LV2_Atom_Vector_Body *v = (LV2_Atom_Vector_Body *)(ev + 1); v->child_size = sizeof(float); v->child_type = a->u_float;
    memcpy(v + 1, a->frame, FRAME_FLOATS(a->K) * sizeof(float));
    seq->atom.size += need; a->frame_ready = 0;
}

/* Audio-thread-only subscription. The UI renews the lease every 500 ms;
 * it expires in audio time if close is not forwarded by the host. */
void argitu_request_ui(void *handle, int active) {
    Aire *a = handle;
    if (!active || !a->ui_lease) {
        a->frame_ready = 0;
        a->peak_in = a->peak_out = 0;
        a->ui_clock = active ? .033f : 0;
    }
    a->ui_lease = active ? (uint32_t)(2 * a->rate) : 0;
}

static void read_ui_requests(Aire *a) {
    const LV2_Atom_Sequence *seq = a->ui_request;
    if (!seq || !a->u_int || seq->atom.type != a->u_sequence ||
        seq->atom.size < sizeof seq->body) return;
    size_t remaining = seq->atom.size - sizeof seq->body;
    const uint8_t *pos = (const uint8_t *)(seq + 1);
    while (remaining >= sizeof(LV2_Atom_Event)) {
        const LV2_Atom_Event *ev = (const LV2_Atom_Event *)pos;
        if (ev->body.size > remaining - sizeof *ev) break;
        size_t body = ((size_t)ev->body.size + 7u) & ~(size_t)7u;
        if (body > remaining - sizeof *ev) break;
        if (ev->body.type == a->u_int && ev->body.size == sizeof(int32_t)) {
            int32_t value; memcpy(&value, ev + 1, sizeof value);
            argitu_request_ui(a, value != 0);
        }
        size_t step = sizeof *ev + body;
        pos += step; remaining -= step;
    }
}

static void run(LV2_Handle h, uint32_t n) {
    Aire *a = h;
#if defined(__SSE2__) || defined(_M_X64)
    const unsigned csr = _mm_getcsr(); _mm_setcsr(csr | 0x8040);   /* sin denormales, solo mientras dura run() */
#endif
    read_ui_requests(a);
    if (a->ui_lease && n >= a->ui_lease) argitu_request_ui(a, 0);
    else if (a->ui_lease) a->ui_lease -= n;
    const int metering = a->ui_lease != 0;
    if (a->port[P_LATENCY]) *a->port[P_LATENCY] = (float)a->latency;
    if (a->notify) { if (a->u_vector) send_frame(a); }
    const float *il = a->port[P_IN_L], *ir = a->port[P_IN_R]; float *ol = a->port[P_OUT_L], *or = a->port[P_OUT_R];
    if (il && ir && ol && or) {
        const float goal = param(a, P_ENABLED) > .5f ? expf(DB2LN * param(a, P_GAIN)) : 1, k = 1 - expf(-1 / (.01f * a->rate));
        if (!a->primed) a->out_gain = goal;
        float g = a->out_gain, pi = a->peak_in, po = a->peak_out;
        for (uint32_t i = 0; i < n;) {
            const int quarter = a->hop / 4; uint32_t c = (uint32_t)(quarter - a->fill % quarter); if (c > n - i) c = n - i;
            float *r0 = a->ring[0] + a->wpos, *r1 = a->ring[1] + a->wpos; const float *q0 = a->outq[0] + a->fill, *q1 = a->outq[1] + a->fill;
            for (uint32_t j = 0; j < c; j++) {
                float x = il[i + j], y = ir[i + j]; const float ax = fabsf(x), ay = fabsf(y);
                x = ax < 1e6f ? x : 0; y = ay < 1e6f ? y : 0;      /* NaN e infinitos fuera */
                r0[j] = x; r1[j] = y; if (metering) pi = fmaxf(pi, fmaxf(fabsf(x), fabsf(y)));
                g += k * (goal - g); if (fabsf(goal - g) < 1e-6f) g = goal;
                const float u = q0[j] * g, v = q1[j] * g; ol[i + j] = u; or[i + j] = v; if (metering) po = fmaxf(po, fmaxf(fabsf(u), fabsf(v)));
            }
            i += c; a->fill += (int)c; a->wpos = (a->wpos + (int)c) & (a->ring_n - 1);
            if (a->fill % quarter) continue;
            switch (a->fill / quarter) {
                case 1: stage_analyse(a); break;
                case 2: stage_detect(a); break;
                case 3: if (!a->flat) design(a, a->dual); break;
                case 4: a->fill = 0; a->peak_in = pi; a->peak_out = po; stage_filter(a); pi = a->peak_in; po = a->peak_out; break;
            }
        }
        a->out_gain = g; a->peak_in = pi; a->peak_out = po;
    }
    if (a->port[P_LOUDNESS]) *a->port[P_LOUDNESS] = a->loudness;
#if defined(__SSE2__) || defined(_M_X64)
    _mm_setcsr(csr);
#endif
}

/* The VST3 adapter consumes the same telemetry frame as the LV2 UI. */
int argitu_frame_ready(void *handle) { return ((Aire *)handle)->frame_ready; }
uint32_t argitu_take_frame(void *handle, float *destination, uint32_t capacity) {
    Aire *a = handle;
    const uint32_t length = FRAME_FLOATS(a->K);
    if (!a->frame_ready || capacity < length) return 0;
    memcpy(destination, a->frame, length * sizeof(float)); a->frame_ready = 0;
    return length;
}

static const LV2_Descriptor descriptor = { ARGITU_URI, instantiate, connect_port, activate, run, NULL, cleanup, NULL };
LV2_SYMBOL_EXPORT const LV2_Descriptor *lv2_descriptor(uint32_t i) { return i ? NULL : &descriptor; }
