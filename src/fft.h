/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Enrique Hurtado */
/* FFT compleja Stockham radix-4, datos separados re/im para que el compilador vectorice. */
#ifndef ARGITU_FFT_H
#define ARGITU_FFT_H
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct { int n; float *tw, *tr, *ti; } Fft;

static int fft_init(Fft *f, int n) {
    f->n = n;
    f->tw = malloc(sizeof(float) * 6 * (size_t)n);
    f->tr = calloc((size_t)n, sizeof(float));
    f->ti = calloc((size_t)n, sizeof(float));
    if (!f->tw || !f->tr || !f->ti) return 0;
    float *t = f->tw;
    for (int m = n; m >= 4; m /= 4)
        for (int j = 1; j <= 3; j++)            /* por etapa: w1r[] w1i[] w2r[] w2i[] w3r[] w3i[] */
            for (int part = 0; part < 2; part++)
                for (int p = 0; p < m / 4; p++) {
                    double a = -2.0 * M_PI * j * p / m;
                    *t++ = (float)(part ? sin(a) : cos(a));
                }
    return 1;
}
static void fft_free(Fft *f) { free(f->tw); free(f->tr); free(f->ti); }

/* Transformada directa in situ, sin normalizar. Inversa: fft_run(f, im, re). */
static void fft_run(const Fft *f, float *re, float *im) {
    float *xr = re, *xi = im, *yr = f->tr, *yi = f->ti;
    const float *tw = f->tw;
    int n = f->n, s = 1;
    for (; n >= 4; n /= 4, s *= 4) {
        const int m = n / 4;
        const float *w = tw; tw += 6 * m;
        if (s == 1) {
            const float *restrict ar = xr, *restrict ai = xi; float *restrict br = yr, *restrict bi = yi;
            #pragma GCC ivdep
            for (int p = 0; p < m; p++) {
                float a = ar[p] + ar[p+2*m], b = ai[p] + ai[p+2*m], c = ar[p] - ar[p+2*m], d = ai[p] - ai[p+2*m];
                float e = ar[p+m] + ar[p+3*m], g = ai[p+m] + ai[p+3*m], h = ar[p+m] - ar[p+3*m], q = ai[p+m] - ai[p+3*m];
                float r1 = c + q, i1 = d - h, r2 = a - e, i2 = b - g, r3 = c - q, i3 = d + h;
                br[4*p] = a + e;                          bi[4*p] = b + g;
                br[4*p+1] = r1*w[p] - i1*w[m+p];          bi[4*p+1] = r1*w[m+p] + i1*w[p];
                br[4*p+2] = r2*w[2*m+p] - i2*w[3*m+p];    bi[4*p+2] = r2*w[3*m+p] + i2*w[2*m+p];
                br[4*p+3] = r3*w[4*m+p] - i3*w[5*m+p];    bi[4*p+3] = r3*w[5*m+p] + i3*w[4*m+p];
            }
        } else for (int p = 0; p < m; p++) {
            const float *restrict ar = xr + s*p, *restrict ai = xi + s*p;
            float *restrict br = yr + 4*s*p, *restrict bi = yi + 4*s*p;
            const float w1r = w[p], w1i = w[m+p], w2r = w[2*m+p], w2i = w[3*m+p], w3r = w[4*m+p], w3i = w[5*m+p];
            const int k = s*m;
            #pragma GCC ivdep
            for (int q = 0; q < s; q++) {
                float a = ar[q] + ar[q+2*k], b = ai[q] + ai[q+2*k], c = ar[q] - ar[q+2*k], d = ai[q] - ai[q+2*k];
                float e = ar[q+k] + ar[q+3*k], g = ai[q+k] + ai[q+3*k], h = ar[q+k] - ar[q+3*k], u = ai[q+k] - ai[q+3*k];
                float r1 = c + u, i1 = d - h, r2 = a - e, i2 = b - g, r3 = c - u, i3 = d + h;
                br[q] = a + e;                      bi[q] = b + g;
                br[q+s] = r1*w1r - i1*w1i;          bi[q+s] = r1*w1i + i1*w1r;
                br[q+2*s] = r2*w2r - i2*w2i;        bi[q+2*s] = r2*w2i + i2*w2r;
                br[q+3*s] = r3*w3r - i3*w3i;        bi[q+3*s] = r3*w3i + i3*w3r;
            }
        }
        float *t = xr; xr = yr; yr = t; t = xi; xi = yi; yi = t;
    }
    if (n == 2) {
        const float *restrict ar = xr, *restrict ai = xi; float *restrict br = yr, *restrict bi = yi;
        for (int q = 0; q < s; q++) {
            br[q] = ar[q] + ar[q+s]; bi[q] = ai[q] + ai[q+s];
            br[q+s] = ar[q] - ar[q+s]; bi[q+s] = ai[q] - ai[q+s];
        }
        xr = yr; xi = yi;
    }
    if (xr != re) { memcpy(re, xr, sizeof(float) * (size_t)f->n); memcpy(im, xi, sizeof(float) * (size_t)f->n); }
}
#endif
