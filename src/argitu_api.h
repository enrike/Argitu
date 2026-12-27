/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Enrique Hurtado */
#pragma once
#include "argitu.h"
#include "lv2/core/lv2.h"
#include "lv2/ui/ui.h"
#ifdef __cplusplus
extern "C" {
#endif
const LV2_Descriptor *lv2_descriptor(uint32_t index);
void argitu_request_ui(void *handle,int active);
int argitu_frame_ready(void *handle);
uint32_t argitu_take_frame(void *handle,float *destination,uint32_t capacity);
#if defined(_WIN32) || defined(__APPLE__) || defined(__linux__)
void *argitu_ui_open(void *parent, LV2UI_Write_Function write, LV2UI_Controller con, LV2UI_Touch *touch_feature, LV2UI_Resize *resize_feature, int width,int height);
void argitu_ui_close(void *handle);
int argitu_ui_visible(void *handle);
void argitu_ui_resize(void *handle,int width,int height);
void argitu_ui_param(void *handle,uint32_t port,float value);
void argitu_ui_frame(void *handle,const float *frame,uint32_t length);
void argitu_ui_set_poll(void *handle,void (*poll)(void *),void *context);
void argitu_ui_wheel(void *handle,float distance);
#if defined(__linux__)
void argitu_ui_tick(void *handle);
#endif
#endif
#ifdef __cplusplus
}
#endif
