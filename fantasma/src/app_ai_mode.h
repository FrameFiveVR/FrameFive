#pragma once
/*
 * app_ai_mode - the player's AR passthrough session for SLR AI masks.
 *
 * Gated on the existing SLR AR descriptor.  On requests stereo camera +
 * correction and the native ASVR worker, keeps ordinary opaque video while
 * any prerequisite loads, and restores the viewer's camera/frame-generation
 * settings on Off.
 */
#include "app_ai_mask.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The current play request supplied arAi. Restore the global user's choice
 * only for compatible SLR AR content; ordinary playback stays opaque. */
void app_ai_mode_set_request(const ar_ai_request *ai);
void app_ai_mode_new_session(void);
void app_ai_mode_set(int enabled);
void app_ai_mode_toggle(void);
/* Thread-safe request from the settings/test server; applied by the player. */
void app_ai_mode_request(int enabled);
void app_ai_mode_tick(void);
void app_ai_mode_stop(void);

/* Button visibility: SLR + AR (whether or not the mask is usable). */
int app_ai_mode_present(void);
/* Can it be turned On (valid descriptor/FPS/supported geometry)? */
int app_ai_mode_available(void);
int app_ai_mode_enabled(void);
/* Background mask/index loading only; must never gate video startup. */
int app_ai_mode_loading(void);
/* Saved user preference (also true during loading/warmup, until turned Off). */
int app_ai_mode_requested(void);
const char *app_ai_mode_label(void);
const char *app_ai_mode_reason(void);

/* A seek keeps the requested On preference but starts a new mask generation. */
void app_ai_mode_seek(void);
/* The displayed media timeline origin (seconds * 1e6); 0 when none. */
void app_ai_mode_set_origin(int64_t origin_us);

#ifdef __cplusplus
}
#endif
