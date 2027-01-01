/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * O que o app_vr.c e o desenhista do PS5VR pedem e este app nao usa:
 * camera, maos, mascara de IA, som 3D, Dolby Vision. */
#include "app_ai_mode.h"
#include "app_passthrough.h"
#include "app_passthrough_timing.h"
#include "dv_rpu.h"
#include "eng_direct_mem.h"
#include "eng_hw.h"
#include "eng_vr_audio.h"
#include "vr_system.h"
#include <string.h>

int app_ai_mode_enabled(void) { return 0; }
void app_passthrough_tick(int tracked, double hz, int flat) { (void)tracked; (void)hz; (void)flat; }
void app_passthrough_suspend(void) {}
void ar_timing_begin(uint64_t f, uint64_t p, const float q[4], const float l[4], const float r[4], int t)
{ (void)f; (void)p; (void)q; (void)l; (void)r; (void)t; }
void ar_timing_gpu(uint64_t a, uint64_t b, int c) { (void)a; (void)b; (void)c; }
void ar_timing_present(uint64_t a, uint64_t b, int c, int d) { (void)a; (void)b; (void)c; (void)d; }
void ar_timing_rendered(int a) { (void)a; }
void vr_system_tick(void) {}
void vr_system_shutdown(void) {}
int vr_hands_suspend(void) { return 0; }
int vr_camera_access_prepare(void) { return 0; }
void eng_vr_audio_set_head(const float q[4], int tracked) { (void)q; (void)tracked; }
int eng_hw_is_ps5_pro(void) { return 0; }
void eng_direct_mem_get_stats(eng_direct_mem_stats_t *o) { memset(o, 0, sizeof *o); }
volatile double eng_vr_slot_hz, eng_vr_picture_delay_s;
