/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Enrique Hurtado */
/* Argitu — Adaptive Spectral EQ - definiciones comunes al motor y a la interfaz. */
#ifndef ARGITU_H
#define ARGITU_H
#include <math.h>
#include <stdint.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#if defined(_MSC_VER) && !defined(__cplusplus)
#define restrict __restrict
#endif

#define ARGITU_URI    "urn:argitu:spectral-eq:2"
#define ARGITU_UI_URI "urn:argitu:spectral-eq:2#ui"

enum {
    P_IN_L, P_IN_R, P_OUT_L, P_OUT_R,
    P_RECOVER, P_TAME, P_BIAS, P_BRIGHTEN, P_BOOST, P_LOW, P_HIGH, P_MIX, P_GAIN, P_DELTA, P_LATENCY,
    P_ENABLED, P_DETAIL, P_SPEED, P_LINK, P_MS,
    P_SUB, P_MUD, P_BOX, P_HARSH, P_SIZZLE,
    P_LOUDNESS, P_NOTIFY, P_UI_REQUEST, P_COUNT
};
#define ZONES 5
static const float zone_hz[ZONES] = { 60.f, 250.f, 900.f, 3200.f, 8500.f };

/* Escala auditiva: 6 bandas por ERB (ancho de banda rectangular equivalente). */
#define BANDS_PER_ERB 6
#define KMAX 256
static inline double hz_to_erb(double f) { return 21.4 * log10(1.0 + 0.00437 * f); }
static inline double erb_to_hz(double e) { return (pow(10.0, e / 21.4) - 1.0) / 0.00437; }
static inline double band_hz(double b)   { return erb_to_hz(hz_to_erb(20.0) + b / BANDS_PER_ERB); }

/* Trama que el motor envia a la interfaz: cabecera + espectro + dos curvas de ganancia. */
enum { F_BANDS, F_LOUDNESS, F_PEAK_IN, F_PEAK_OUT, F_DUAL, F_HEADER };
#define FRAME_FLOATS(k) (F_HEADER + 3 * (k))
#endif
