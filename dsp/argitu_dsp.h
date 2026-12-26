/*
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Enrique Hurtado
 * This program is distributed under the GNU General Public License version 3.
 * See LICENSE for license terms and warranty disclaimer.
 */

#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct ArgituDSP ArgituDSP;
enum { ARGITU_LATENCY = 2048, ARGITU_PARAM_COUNT = 10 };
enum ArgituParam { ARGITU_LIFT, ARGITU_DAMPEN, ARGITU_BALANCE, ARGITU_TILT,
 ARGITU_CONTOUR, ARGITU_LOW, ARGITU_HIGH, ARGITU_MIX, ARGITU_OUTPUT, ARGITU_DELTA };
/* One instance per stereo stream. Parameters are in LV2/plain units. */
ArgituDSP *argitu_create(double rate);
void argitu_destroy(ArgituDSP *dsp);
void argitu_reset(ArgituDSP *dsp);
uint32_t argitu_frames_until_update(const ArgituDSP *dsp);
/* No allocation during processing. Null inputs represent silence. */
void argitu_process(ArgituDSP *dsp, uint32_t frames, const float *left,
 const float *right, float *out_left, float *out_right,
 const float params[ARGITU_PARAM_COUNT]);
#ifdef __cplusplus
}
#endif
