#pragma once
#include "app_passthrough_core.h"
#include "eng_agc_vr_camera_math.h"
typedef int (*ar_calibration_fn)(eng_agc_camera_calibration *out);
#ifdef __cplusplus
extern "C" {
#endif
void app_passthrough_bind(void *acquire, void *release, void *size, void *mesh, ar_calibration_fn calibration);
/* Starts off; the first two diagnostic choices use one camera for both eyes. */
void app_passthrough_cycle(int direction);
/* Idempotent setters for the AR session (no uncertain cycling). */
void app_passthrough_set_mode(int mode);
void app_passthrough_set_correction(int on);
int  app_passthrough_mode(void);
int  app_passthrough_correction(void);
/* The AI session allows the immersive 180/fisheye underlay. */
void app_passthrough_set_immersive(int on);
int app_passthrough_enabled(void);
void app_passthrough_motion_cycle(void);
const char *app_passthrough_motion_label(void);
const char *app_passthrough_label(void);
void app_passthrough_tick(int tracked, double slot_hz,int flat_view);
void app_passthrough_suspend(void);
/* Camera cleanup quality and room brightness; kept while the camera is off
 * and never starts it. */
void app_passthrough_set_filter(int mode, int brightness_pct);
/* 1 when a filter is chosen but nothing but the raw camera can be shown. */
int app_passthrough_filter_unavailable(void);
#ifdef __cplusplus
}
#endif
