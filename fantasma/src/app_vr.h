/*
 * app_vr - PSVR2 output for the PS5VR build (APP_VR).
 *
 * The player hands a VR format to app_vr_start when a VR video's first frame
 * is ready; from then on every loop iteration calls app_vr_begin_frame (Hmd2
 * paces it to the headset) and draws through eng_agc_blit_yuv / eng_agc_vr_draw,
 * and the engine hands each finished frame back to Hmd2. In a normal PS5VR
 * build every call is a no-op and app_vr_parse finds no format.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct app_vr_format {
    int projection;     /* 360, 180, 1 = fisheye, or 0 = flat screen */
    int stereo;         /* 0 mono, 1 side by side, 2 top-bottom, 5 frame sequential */
    int fov;            /* fisheye: the lens' field of view, degrees (0 = 190) */
} app_vr_format;

/* Picture options (defaults: sharpen -1 = auto, 10-bit, eye 0 = 2816 px). */
typedef struct app_vr_options {
    int sharpen;        /* -1 auto, 0 off, 1 sharpen, 2 upscale + sharpen */
    int bits;           /* 8, 10, or 16 = float (HDR video, app_vr_hdr) (at start) */
    int eye_px;         /* per-eye buffer size, 1024..4096; 0 = default (at start) */
    int swap;           /* stereo: the eyes are the other way round */
    float screen_deg;   /* flat screen width in degrees; 0 = 70 */
    float screen_dist;  /* legacy inverse flat magnification value; neutral = 2.5 */
    float dome_shift;   /* legacy name: centred immersive zoom amount, -0.3 .. 0.6 */
} app_vr_options;
void app_vr_set_options(const app_vr_options *o);
void app_vr_get_options(app_vr_options *o);
/* The video format, changed while running (playback start, the VR menu). */
void app_vr_set_format(const app_vr_format *fmt);
void app_vr_get_format(app_vr_format *fmt);
/* Where the head points in the video's space: yaw clockwise, pitch up (deg). */
void app_vr_head_dir(float *yaw, float *pitch);
/* 1 while the headset is on the head (polled at most twice a second). */
int  app_vr_worn(void);
/* 1 while a system screen covers ours in the headset (out of the play area,
 * tracking lost, the play-area setup). */
int app_vr_system_screen(void);
/* Internal camera/tracker restart, not the viewer removing the headset.
 * Library auto-recentring must not treat this short recovery as a new wear. */
int app_vr_tracking_transition(void);
/* Keep the library's world origin independent of video recentering. Never
 * infer a replacement origin from a pose sampled after a tracker restart. */
/* 1 once after a headset reinit centred the view on the viewer. */
int app_vr_take_reinit_centred(void);
void app_vr_save_library_origin(void);
void app_vr_restore_library_origin(void);
/* Show the headset's view on the TV (Hmd2 mirroring); off by default. */
void app_vr_set_mirror(int on);
/* Whether Hmd2 mirroring is actually on now (the TV shows the headset). */
int app_vr_mirror_on(void);

/* "360_tb", "360_sbs", "360", "180_sbs", "180", "flat_sbs", "flat_fs", "flat"
 * (case and separators ignored; "lr" = sbs, "ou" = tb, "fs"/"fseq" = frame
 * sequential). 1 if s names a VR format. */
int  app_vr_parse(const char *s, app_vr_format *out);
/* Guess the format from a file name or title ("..._360_TB.mp4"). */
int  app_vr_guess(const char *name, app_vr_format *out);
/* Check a 180/360 guess against the decoded frame's shape: pick the stereo
 * layout that fits it, or fall back to a flat screen if none does. */
void app_vr_fit_frame(app_vr_format *f, int w, int h);

/* Enter VR output (fmt NULL: nothing playing - the empty space). 0 on success. */
/* Loads the headset modules; must run before the sandbox is opened. */
int  app_vr_preload(void);
/* 1 when the firmware has no export table and ps5vr-helper did not answer. */
int  app_vr_helper_missing(void);
/* Binds the named exports of another VR system library (before the sandbox
 * opens). 0 when all were found. */
int  app_vr_bind(const char *lib, const char *const *names, void **slots, int n);
/* The predicted display time of the frame being drawn (tracker time). */
uint64_t app_vr_frame_time(void);
/* Logs whether hand tracking's camera opens succeed. */
int app_vr_camera_probe(void);
/* Where a library bound by export offsets (libSceVrTracker2, libSceVrHand) is
 * loaded, and which firmware's table it matched in *fw (1360 for 13.60);
 * 0 if not bound that way. */
uintptr_t app_vr_lib_base(const char *lib, int *fw);
/* The head position in tracker space (metres) and the rotation from tracker
 * space to the space the picture and panels are drawn in. */
void app_vr_head_pose(float pos[3], float yaw_q[4]);
/* A Sense controller (0 left, 1 right): head-relative position (m) and
 * orientation in picture space, its buttons and stick. 1 when tracked. */
int app_vr_controller(int side, float pos[3], float q[4], uint32_t *buttons, float stick[2]);
/* A tracker-space point (a hand joint) into head-relative picture space. */
void app_vr_to_view(const float p[3], float out[3]);
/* The headset's rumble, 0 (off) to 25. */
void app_vr_vibrate(int strength);
/* A Sense controller's motor (side 0 left, 1 right): strength 0..1 for
 * `seconds`, then off by itself (app_vr_controller, every frame, turns it
 * off). A short one is the click a press on a panel gives. */
void app_vr_controller_pulse(int side, float strength, float seconds);
/* The head orientation in tracker space. */
void app_vr_head_quat(float q[4]);
/* Eye tracking: Hmd2's gaze result (0x38 bytes); its return code. */
int app_vr_gaze(void *result);
/* Where the eyes look (unit vector, picture space); 1 when tracked. */
int app_vr_gaze_dir(float dir[3]);
/* The headset VideoOut port (bus 32), -1 when the session is off. */
int app_vr_port(void);
int  app_vr_start(const app_vr_format *fmt, int user_id);
void app_vr_stop(void);
/* Stop and start again (new eye-buffer format). */
int  app_vr_restart(void);
/* The camera is opened only for an AR session (before tracker init). */
/* Reinitializes the tracker (not merely presentation), returns 0 on success.
 * Failure restores ordinary tracking where possible and leaves AR opaque. */
int app_vr_request_camera(int on);
int app_vr_camera_release(void);
/* HDR in the headset (vr_hdr.h): float eye buffers while an HDR video plays
 * and the setting allows it. video -1 keeps the last one said. Restarts a
 * running session when the buffers change; 1 when they did, 0 if not. */
int  app_vr_hdr(int allowed, int video);
/* Whether the eye buffers are float now (an HDR video in HDR). */
int  app_vr_hdr_on(void);
/* Everything down, before the app ends. */
void app_vr_shutdown(void);
int  app_vr_active(void);
/* Sleep to the next 60 Hz slot (the headset shows each frame we submit for two
 * 120 Hz refreshes, so slot-aligned frames keep an even cadence). */
void app_vr_wait_slot(void);
/* The rate of those slots (Hz). */
double app_vr_slot_hz(void);
/* Full-rate rendering: a picture each 120 Hz refresh (slots of 8.3 ms) instead
 * of each other one - for 24 fps film, 5 refreshes a picture rather than 2.5.
 * 0 on success; the slots follow at once. */
int app_vr_set_full_rate(int on);
/* Begin a headset frame and set the engine's view; 0 when it may be drawn. */
int  app_vr_begin_frame(void);
/* Face the video's front where the viewer looks now (and undo a turn by hand). */
void app_vr_recenter(void);
/* The picture turned round the viewer by hand (R1 and the DualSense's left
 * stick, vr_pad_move.h): its front yaw degrees clockwise and pitch degrees up
 * from the recentred front, its horizon level. The whole space the picture is
 * drawn in turns with it - a flat screen's own OSD, the panels placed in it -
 * and the head, the controllers and the sound are read in it as before. Shown
 * only while in use (the player, while a video is open; the library places its
 * panels itself). Kept until recentred; a new session starts at 0. */
void app_vr_set_turn(float yaw, float pitch);
void app_vr_get_turn(float *yaw, float *pitch);
void app_vr_use_turn(int on);

#ifdef __cplusplus
}
#endif
