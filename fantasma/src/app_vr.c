/* DERIVADO de PS5VR app/src/app_vr.c (commit 88a7dd3, GPL-3.0-or-later), por
 * ferramentas/adaptar_ps5vr.py. Mudancas: as funcoes do headset e a porta 32
 * sao as do fantasma.c; nenhuma biblioteca da Sony e carregada; a busca por
 * enderecos, e a camera sairam; os controles e seus motores sao os do fantasma.c. */
/*
 * app_vr - PSVR2 output for the PS5VR build. See app_vr.h.
 *
 * Hmd2 and VrTracker2 are system modules: they are loaded with
 * sceSysmoduleLoadModule and their functions found through sceKernelDlsym, or,
 * where an app may not dlsym them, at this firmware's export offsets after a
 * module-name and rodata check (vr_exports.h). The frame setup is the one
 * Horizon Call of the Mountain uses (ps5vr/research/hmd2-notes.md): a type 0x10
 * layer whose two textures are the same side-by-side eye buffer, with per-eye
 * viewports, FOV tangents, the device pose and the predicted display time.
 */
#include "app_vr.h"
#include "vr_hdr.h"

#include <ctype.h>
#include <string.h>

#ifdef APP_VR
#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include "eng_agc_runtime.h"
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include "eng_boot_trace.h"
#include "eng_vr_audio.h"
#include "vr_system.h"
#include "app_passthrough.h"
#include "app_ai_mode.h"
#include "app_passthrough_timing.h"
#include "fantasma.h"

typedef fan_size_align SizeAlign;

#define HMD2_FUNCS(X)                                                                        \
    X(int, sceHmd2Initialize, (const void *param))                                          \
    X(int, sceHmd2Open, (int user_id, int type, int index, const void *param))               \
    X(int, sceHmd2GetDeviceInformation, (void *info))                                        \
    X(int, sceHmd2GetFieldOfViewWithoutHandle, (void *fov))                                  \
    X(SizeAlign, sceHmd2ReprojectionQueryBufferSizeAlign, (void))                            \
    X(SizeAlign, sceHmd2ReprojectionQueryDisplayBufferSizeAlign, (void))                     \
    X(int, sceHmd2ReprojectionInitialize, (const void *param, const void *reserved))         \
    X(int, sceHmd2ReprojectionEnableVrMode, (uint64_t mode))                                 \
    X(int, sceHmd2ReprojectionDisableVrMode, (void))                                         \
    X(int, sceHmd2ReprojectionBeginFrame, (uint64_t frame))                                  \
    X(int, sceHmd2ReprojectionGetPredictedDisplayTime, (uint64_t frame, uint64_t *time))     \
    X(int, sceHmd2ReprojectionSetParam, (uint32_t buffer, uint64_t frame, const void *param, \
                                         const void *trace))                               \
    X(int, sceHmd2ReprojectionSetRenderConfig, (uint64_t half_rate, uint64_t r0, uint64_t r1)) \
    X(SizeAlign, sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign, (void))                \
    X(SizeAlign, sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign, (void))             \
    X(int, sceHmd2ReprojectionSetMirroringOption, (const void *opt))                       \
    X(int, sceHmd2ReprojectionEnableMirroring, (const void *param))                        \
    X(int, sceHmd2ReprojectionDisableMirroring, (void))                                    \
    X(int, sceHmd2ReprojectionTerminate, (void))                                           \
    X(int, sceHmd2Close, (int handle))                                                     \
    X(int, sceHmd2Terminate, (void))
/* Not on every firmware (5.50-8.40 lack the camera opens); each use checks for
 * NULL, so VR runs without them. */
#define HMD2_OPT_FUNCS(X)                                                                    \
    X(int, sceHmd2InternalImageOpenBySlot, (int slot))                                     \
    X(int, sceHmd2InternalImageStopBySlot, (int slot))                                     \
    X(int, sceHmd2InternalImageCloseBySlot, (int slot))                                    \
    X(int, sceHmd2InternalLedDetectorOpenBySlot, (int slot))                               \
    X(int, sceHmd2InternalLedDetectorStopBySlot, (int slot))                               \
    X(int, sceHmd2InternalLedDetectorCloseBySlot, (int slot))                              \
    X(int, sceHmd2GazeGetResult, (const void *param, void *result))                        \
    X(int, sceHmd2SetVibration, (int handle, int strength))                        \
    X(int, sceHmd2InternalGazeStart, (void))                                               \
    X(int, sceHmd2InternalGazeStop, (void))
#define VRTRACKER2_FUNCS(X)                                                                  \
    X(int, sceVrTracker2QueryMemory, (const void *param, void *out))                         \
    X(int, sceVrTracker2Initialize, (const void *param))                                     \
    X(int, sceVrTracker2RegisterDevice, (int type, int handle))                              \
    X(int, sceVrTracker2GetResult, (const void *param, void *result))                        \
    X(int, sceVrTracker2UnregisterDevice, (int handle))                                      \
    X(int, sceVrTracker2Finalize, (void))
#define DECLARE_PTR(ret, name, args) static ret(*name) args;
HMD2_FUNCS(DECLARE_PTR)
HMD2_OPT_FUNCS(DECLARE_PTR)
VRTRACKER2_FUNCS(DECLARE_PTR)

#define SYSMODULE_HMD2       0x12a
#define SYSMODULE_VRTRACKER2 0x12b
#define VR_MODE_120HZ        0x2000f

#define VR_QUEUE_FULL        ((int)0x8A72001A)
#define VO_BUSY              ((int)0x80290009)
/* Per-eye buffer. It is spread evenly in tangent space, so the centre gets the
 * fewest texels per degree - where the lens puts the panel's most (20+ px/deg).
 * 2816 gave the centre ~15 px/deg after the overscan; 4096 gives ~22, a sharper
 * centre for 8K sources, for ~0.5 ms more GPU per frame (8K: 2.2-2.6 ms) and
 * 3 x 64 MB more direct memory. app_vr_set_options can change it. */
#define EYE_DEFAULT          4096
#define EYE_W                g.eye
#define EYE_H                g.eye
#define NUM_BUFFERS          3
/* Margin the reprojection turns into while the head moves between projections
 * (one video frame, up to ~33 ms). */
#define OVERSCAN             1.15f
/* 120 Hz output with half-rate rendering (Horizon's setup): every frame we
 * submit is shown for exactly two refreshes, so 60 fps video gets 2 refreshes
 * per frame and 30 fps gets 4 - no 90 Hz 1/2 alternation. Hmd2's BeginFrame
 * does not hold us back, so the 60 Hz cadence is ours. */
#define FRAME_US             16667
/* the slot length: FRAME_US, or half of it at full rate (app_vr_set_full_rate) */
static unsigned s_frame_us = FRAME_US;

int sceSysmoduleLoadModule(uint32_t id);
const char *sceKernelGetFsSandboxRandomWord(void);
int sceKernelLoadStartModule(const char *path, size_t argc, const void *argv, uint32_t flags,
                             void *opt, int *res);
int sceKernelDlsym(int handle, const char *name, void **addr);
int sceKernelAllocateDirectMemory(int64_t start, int64_t end, size_t len, size_t align, int type,
                                  int64_t *offset);
int sceKernelMapDirectMemory(void **addr, size_t len, int prot, int flags, int64_t offset,
                             size_t align);
int sceKernelUsleep(unsigned usec);
uint64_t sceKernelGetProcessTime(void);
int sceSystemServiceGetStatus(void *status);   /* SceSystemServiceStatus: +4 UI overlaid, +8 out of the VR play area */

/* libSceVideoOut; on bus type 32 the port is Hmd2's "VR driver". */
typedef struct { void *data, *metadata, *reserved0, *reserved1; } vo_buffer_t;
typedef struct { uint8_t reserved[80]; } vo_attribute_t;
int sceVideoOutOpen(int user_id, int bus_type, int index, const void *param);
int sceVideoOutClose(int handle);
void sceVideoOutSetBufferAttribute2(void *attr, uint64_t format, uint32_t tiling, uint32_t width,
                                    uint32_t height, uint64_t option, uint32_t reserved0,
                                    uint64_t reserved1);
int sceVideoOutRegisterBuffers2(int handle, int set_index, int start_index, void *buffers,
                                int count, void *attr, int category, void *option);
int sceVideoOutUnregisterBuffers(int handle, int set_index);
int sceVideoOutSubmitFlip(int handle, int index, int flip_mode, int64_t flip_arg);
int sceVideoOutConfigureOutput(int handle, uint64_t mode, const void *options, const void *r0,
                               uint64_t r1);

#define sceVideoOutOpen fan_sceVideoOutOpen
#define sceVideoOutClose fan_sceVideoOutClose
#define sceVideoOutSetBufferAttribute2 fan_sceVideoOutSetBufferAttribute2
#define sceVideoOutRegisterBuffers2 fan_sceVideoOutRegisterBuffers2
#define sceVideoOutUnregisterBuffers fan_sceVideoOutUnregisterBuffers
#define sceVideoOutSubmitFlip fan_sceVideoOutSubmitFlip
#define sceVideoOutConfigureOutput fan_sceVideoOutConfigureOutput
#define scePadOpen fan_scePadOpen
#define scePadVrControllerReadState fan_scePadVrControllerReadState

/* -- module loading -------------------------------------------------------- */
typedef struct { const char *name; uint32_t offset; } export_sig_t;
typedef struct { uint32_t va; const char *text; } export_anchor_t;
typedef struct {
    int fw;
    const export_sig_t *exports;
    size_t count;
    const export_anchor_t *anchor;
} export_table_t;
#define COUNT(a) (sizeof(a) / sizeof *(a))
/* The libraries bound by export offsets: which firmware's table, and where. */
static int s_camera_wanted;
#include "app_camera_slots.h"
static app_camera_slot s_hand_image = { .number = 2 };
static app_camera_slot s_hand_led = { .number = 1 };
static app_camera_slot s_ar_image = { .number = 1 };
static uint8_t s_tracker_params[0x48];
static int s_tracker_initialized, s_tracker_registered;

int app_vr_helper_missing(void) { return 0; }

static void *direct_alloc(size_t size, size_t align)
{
    size = (size + 0xffff) & ~(size_t)0xffff;
    int64_t off = 0;
    void *va = NULL;
    if (sceKernelAllocateDirectMemory(0, (int64_t)16 << 30, size, align, 12 /* WB_ONION */, &off) != 0 ||
        sceKernelMapDirectMemory(&va, size, 0x33, 0, off, align) != 0) {
        eng_bt("vr: direct alloc 0x%zx failed", size);
        return NULL;
    }
    memset(va, 0, size);
    return va;
}

/* -- state ----------------------------------------------------------------- */
typedef struct { void *layers; uint32_t count; uint32_t pad; } layer_set_t;

static struct {
    int loaded;            /* modules resolved, Hmd2 open, tracker up, reprojection ready */
    int user;              /* the user the session is for */
    int failed;            /* setup failed once: do not retry every video */
    int hmd;
    float fov[4];          /* out, in, top, bottom tangents */
    int active;
    int vh;
    app_vr_format fmt;
    uint8_t layers[NUM_BUFFERS][0x130] __attribute__((aligned(16)));
    layer_set_t sets[NUM_BUFFERS];
    uint64_t frame;
    uint64_t next_begin;   /* process time (us) the next frame may begin */
    int buf;
    float yaw_q[4];        /* tracker space -> video space: base_q, turned (turn_apply) */
    float base_q[4];       /* ... as recentred */
    int new_origin;        /* blanking for a restarted tracker: 1 camera, 2 IMU first */
    int reinit_centred;    /* the view was centred after one (app_vr_take_reinit_centred) */
    float live_yaw;        /* ... the heading its poses hold */
    float turn_yaw, turn_pitch;     /* the picture turned by hand (app_vr_set_turn), degrees */
    int turn_on;                    /* ... shown (app_vr_use_turn) */
    /* the frame begun by app_vr_begin_frame */
    uint64_t t;
    float pd[3], qd[4];
    uint64_t pose_ready_after;
    uint64_t pose_trace_started;
    unsigned pose_trace_index;
    /* A tracker restart (AR camera on/off): both eyes black and the head pose
     * held until the restarted tracker's yaw agrees with the held one. Without
     * its camera it first reports an IMU-only heading tens of degrees off
     * (-63, -81 and 90.5 deg measured) for 1-2 s; drawn, the world swings. */
    int blanking;
    uint64_t blank_started, blank_deadline, live_since, blank_trace_next;
    float held_q[4];
    float library_base[4];
    int library_saved;
    float qe[4];           /* the eye views' orientation: the head's turned 5 degrees down
                            * (measured), the frame the gaze comes in */
    float qrel[4];         /* the eye views in the head's frame: the last tracked pose's, the
                            * measured 5 degrees down until one (kept across sessions) */
    int eye_logged;        /* qrel logged this session */
    int frame_open;
    unsigned submits, errors;
    uint32_t eye;
    app_vr_options opt;
    float head_yaw, head_pitch;     /* video space, degrees */
    int worn;
    uint64_t worn_checked;          /* process time (us) */
    uint8_t info_last[256];         /* the device information last polled (its changes logged) */
    int info_have;
    /* the system's status (sceSystemServiceGetStatus). On PS5 +5 is 1 while a
     * system screen is over ours (play area lost or left, tracking lost, its
     * setup); PS4's +4 (UI overlaid) and +8 (out of the play area) kept too */
    uint8_t sys_last[256];
    int sys_have, out_of_area, ui_overlaid;
} g = { .vh = -1, .yaw_q = {0, 0, 0, 1}, .base_q = {0, 0, 0, 1}, .qd = {0, 0, 0, 1}, .qe = {0, 0, 0, 1}, .qrel = {-0.0436194f, 0, 0, 0.9990482f}, .eye = EYE_DEFAULT, .opt = {-1, 10, 0, 0, 70.0f},
        .worn = 1 };

void app_vr_set_options(const app_vr_options *o)
{
    if (o)
        g.opt = *o;
}

void app_vr_get_options(app_vr_options *o)
{
    if (o)
        *o = g.opt;
}

static int s_hdr_video;

int app_vr_hdr(int allowed, int video)
{
    if (video >= 0)
        s_hdr_video = video != 0;
    const int want = vr_hdr_bits(allowed, s_hdr_video, g.opt.bits);
    if (want == g.opt.bits)
        return 0;
    eng_bt("vr: %s eye buffers (%s)", want == VR_HDR_BITS ? "float" : "10-bit",
           s_hdr_video ? "an HDR video" : "no HDR video");
    g.opt.bits = want;
    if (g.active)
        app_vr_restart();                   /* new eye buffers: the view blinks */
    return 1;
}

int app_vr_hdr_on(void)
{
    return g.opt.bits == VR_HDR_BITS;
}

void app_vr_set_format(const app_vr_format *fmt)
{
    if (fmt) {
        g.fmt = *fmt;
        eng_bt("vr: format projection %d stereo %d", fmt->projection, fmt->stereo);
    }
}

void app_vr_get_format(app_vr_format *fmt)
{
    if (fmt)
        *fmt = g.fmt;
}

uint64_t app_vr_frame_time(void)
{
    return g.t;
}

/* Eye tracking: Hmd2's gaze result (0x38 bytes) for the open headset. */
int app_vr_gaze(void *result)
{
    if (!g.loaded || !sceHmd2GazeGetResult)
        return -1;
    /* Eye tracking runs only when asked for: an ioctl on the Hmd2 device
     * (mode 1); without it the result stays "not valid". */
    static int s_started;
    if (!s_started && sceHmd2InternalGazeStart) {
        s_started = 1;
        eng_bt("vr: eye tracking start -> 0x%08x", sceHmd2InternalGazeStart());
    }
    uint8_t param[0x10];
    memset(param, 0, sizeof param);
    *(uint32_t *)param = sizeof param;
    *(int32_t *)(param + 4) = g.hmd;
    memset(result, 0, 0x38);
    *(uint32_t *)result = 0x38;
    return sceHmd2GazeGetResult(param, result);
}

static void qmul(const float a[4], const float b[4], float o[4]);

/* Where the eyes look, in the space the picture and panels are drawn in. The
 * gaze result: +4 status (0 ok), +0x10 1 = valid, +0x14 a unit direction in
 * headset space (-z forward). 1 when valid. */
int app_vr_gaze_dir(float dir[3])
{
    uint8_t r[0x38];
    if (app_vr_gaze(r) != 0 || *(int32_t *)(r + 4) != 0 || *(uint32_t *)(r + 0x10) != 1)
        return 0;
    const float *gd = (const float *)(r + 0x14);
    float head[4];
    qmul(g.yaw_q, g.qe, head);             /* (the eyes' frame: the head's would aim 5 degrees high) */
    /* v' = v + 2w (q x v) + 2 q x (q x v) */
    const float x = head[0], y = head[1], z = head[2], w = head[3];
    const float tx = 2 * (y * gd[2] - z * gd[1]), ty = 2 * (z * gd[0] - x * gd[2]),
                tz = 2 * (x * gd[1] - y * gd[0]);
    dir[0] = gd[0] + w * tx + (y * tz - z * ty);
    dir[1] = gd[1] + w * ty + (z * tx - x * tz);
    dir[2] = gd[2] + w * tz + (x * ty - y * tx);
    return 1;
}

void app_vr_head_quat(float q[4])
{
    memcpy(q, g.qd, sizeof g.qd);
}

static void qmul(const float a[4], const float b[4], float o[4]);

/* -- the PS VR2 Sense controllers ------------------------------------------- */
/* As Horizon opens them: scePadOpen(user, 3 = left / 4 = right, 0, NULL), each
 * registered with the tracker: device 2 takes pad type 3, device 1 type 4
 * (its handle check; 0 is the headset). The pose
 * comes from VrTracker2GetResult with the pad handle; buttons from
 * scePadVrControllerReadState (0x68 bytes: +0 buttons, +4 stick x/y bytes,
 * +0x40 connected). */
int scePadOpen(int user, int type, int index, const void *param);
int scePadVrControllerReadState(int handle, void *state);

/* -- the Sense controllers' motors ---------------------------------------------
 * (after Ghost-VR's psvr2.c) libScePad's DualSense setters refuse a Sense pad
 * (0x80920003); a Sense has its own, scePadVrControllerSetVibrationMode (mode
 * 2) and scePadVrControllerSetVibration (the handle and one intensity byte).
 * The SDK's stubs have neither, so they are found in the libScePad already
 * loaded (never a second copy: it would not see the open pads) - by name, by
 * the 13.60 offsets, or by ps5vr-helper from their NIDs on any firmware. */
int sceKernelGetModuleList(int *handles, size_t num, size_t *actual);
static int (*sceSenseVibrationMode)(int handle, int mode);
static int (*sceSenseVibration)(int handle, uint8_t intensity);
static void sense_vibration_bind(void)
{
    sceSenseVibrationMode = fan_scePadVrControllerSetVibrationMode;
    sceSenseVibration = fan_scePadVrControllerSetVibration;
}

static double s_pulse_until[2];
static int s_pulse_mode[2];

static double mono_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

static struct {
    int handle[2];
    int registered[2];
    int opened;
    uint32_t buttons[2], last_logged[2];
    int connected[2];
} s_ctl = {{-1, -1}, {0, 0}, 0, {0, 0}, {0, 0}, {0, 0}};

static void controllers_open(void)
{
    if (s_ctl.opened || !g.loaded)
        return;
    s_ctl.opened = 1;
    for (int side = 0; side < 2; side++) {
        s_ctl.handle[side] = scePadOpen(g.user, side ? 4 : 3, 0, NULL);
        const int rc = s_ctl.handle[side] >= 0
                           ? sceVrTracker2RegisterDevice(side ? 1 : 2, s_ctl.handle[side]) : -1;
        s_ctl.registered[side] = rc == 0;
        eng_bt("vr: %s controller pad 0x%x, tracker register 0x%08x", side ? "right" : "left",
               s_ctl.handle[side], rc);
    }
    sense_vibration_bind();               /* (now, not on the first click: it may ask the helper) */
}

void app_vr_controller_pulse(int side, float strength, float seconds)
{
    if (side < 0 || side > 1 || !g.active || !s_ctl.registered[side] || !sceSenseVibration)
        return;
    const int h = s_ctl.handle[side];
    if (!s_pulse_mode[side]) {
        s_pulse_mode[side] = 1;
        const int rc = sceSenseVibrationMode ? sceSenseVibrationMode(h, 2) : -1;
        eng_bt("vr: %s controller vibration mode -> 0x%08x", side ? "right" : "left", rc);
    }
    const float a = strength < 0 ? 0 : strength > 1 ? 1 : strength;
    const int rc = sceSenseVibration(h, (uint8_t)(a * 255.0f + 0.5f));
    static int logged;
    if (logged < 3) {
        logged++;
        eng_bt("vr: %s controller pulse %.0f%% %.0f ms -> 0x%08x", side ? "right" : "left", a * 100.0f,
               seconds * 1000.0f, rc);
    }
    s_pulse_until[side] = a > 0 ? mono_s() + (seconds > 0 ? seconds : 0.03) : 0;
}

/* The controller's pose, head-relative, in the space panels are drawn in:
 * position (m) and orientation. 1 when tracked. */
static void passthrough_bind(void) {}

int app_vr_controller(int side, float pos[3], float q[4], uint32_t *buttons, float stick[2])
{
    if (side < 0 || side > 1 || !g.active)
        return 0;
    controllers_open();
    if (!s_ctl.registered[side])
        return 0;
    /* An import the console's libScePad lacks is bound to NULL; read through
     * a volatile so the check is not folded away. */
    int (*volatile read_state)(int, void *) = scePadVrControllerReadState;
    if (!read_state)
        return 0;
    if (s_pulse_until[side] > 0 && mono_s() >= s_pulse_until[side]) {   /* (a pulse ran out) */
        s_pulse_until[side] = 0;
        if (sceSenseVibration)
            sceSenseVibration(s_ctl.handle[side], 0);
    }
    uint8_t st[0x68];
    memset(st, 0, sizeof st);
    const int read = read_state(s_ctl.handle[side], st) == 0;
    s_ctl.connected[side] = read && st[0x40];
    s_ctl.buttons[side] = *(uint32_t *)st;
    if (buttons)
        *buttons = s_ctl.buttons[side];
    if (stick) {
        /* (no reading, or a zeroed state - a controller that is off: centred,
         * not st[]'s zeros, up-left; a real stick never reaches 0,0, it is
         * round) */
        const int live = read && (st[0x40] || st[4] || st[5]);   /* (connected, or a stick off 0,0) */
        stick[0] = live ? (st[4] - 128) / 127.0f : 0.0f;
        stick[1] = live ? (st[5] - 128) / 127.0f : 0.0f;
    }
    static uint8_t res[0x400];
    uint8_t gp[0x20];
    memset(gp, 0, sizeof gp);
    *(uint32_t *)(gp + 0x00) = 0x20;
    *(int32_t *)(gp + 0x04) = s_ctl.handle[side];
    *(uint64_t *)(gp + 0x10) = g.t;
    memset(res, 0, sizeof res);
    const int rc = sceVrTracker2GetResult(gp, res);
    /* (logged while the layout is being confirmed) */
    static uint64_t s_next[2];
    const uint64_t now = sceKernelGetProcessTime();
    if (PS5VR_DEV_TOOLS &&                  /* a development build's diagnostics */
        (now >= s_next[side] || s_ctl.buttons[side] != s_ctl.last_logged[side])) {
        s_next[side] = now + 3000000;
        s_ctl.last_logged[side] = s_ctl.buttons[side];
        const uint32_t *w = (const uint32_t *)res;
        const float *f = (const float *)(res + 0x60);
        eng_bt("vr: ctl %d rc 0x%08x conn %d btn %08x stick %02x%02x %02x%02x | %08x %08x | %.3f %.3f %.3f q %.3f %.3f %.3f %.3f",
               side, rc, s_ctl.connected[side], s_ctl.buttons[side], st[4], st[5], st[6], st[7],
               w[0], w[1], (double)f[0], (double)f[1], (double)f[2], (double)f[4], (double)f[5],
               (double)f[6], (double)f[7]);
    }
    if (rc != 0 || !*(uint32_t *)(res + 4) ||
        sceKernelGetProcessTime() < g.pose_ready_after)
        return 0;
    float p[3], dq[4], t[3];
    memcpy(p, res + 0x60, 12);
    memcpy(dq, res + 0x70, 16);
    for (int k = 0; k < 3; k++)
        t[k] = p[k] - g.pd[k];
    /* into picture space: yaw_q rotation of the offset and the orientation */
    const float x = g.yaw_q[0], y = g.yaw_q[1], z = g.yaw_q[2], w = g.yaw_q[3];
    const float tx = 2 * (y * t[2] - z * t[1]), ty = 2 * (z * t[0] - x * t[2]), tz = 2 * (x * t[1] - y * t[0]);
    pos[0] = t[0] + w * tx + (y * tz - z * ty);
    pos[1] = t[1] + w * ty + (z * tx - x * tz);
    pos[2] = t[2] + w * tz + (x * ty - y * tx);
    qmul(g.yaw_q, dq, q);
    return 1;
}

void app_vr_head_pose(float pos[3], float yaw_q[4])
{
    memcpy(pos, g.pd, sizeof g.pd);
    memcpy(yaw_q, g.yaw_q, sizeof g.yaw_q);
}

/* A tracker-space point (hand joints) into the head-relative picture space. */
void app_vr_to_view(const float p[3], float out[3])
{
    const float t[3] = {p[0] - g.pd[0], p[1] - g.pd[1], p[2] - g.pd[2]};
    const float x = g.yaw_q[0], y = g.yaw_q[1], z = g.yaw_q[2], w = g.yaw_q[3];
    const float tx = 2 * (y * t[2] - z * t[1]), ty = 2 * (z * t[0] - x * t[2]), tz = 2 * (x * t[1] - y * t[0]);
    out[0] = t[0] + w * tx + (y * tz - z * ty);
    out[1] = t[1] + w * ty + (z * tx - x * tz);
    out[2] = t[2] + w * tz + (x * ty - y * tx);
}

/* The headset's rumble, 0 (off) to 25. */
void app_vr_vibrate(int strength)
{
    if (g.loaded && sceHmd2SetVibration)
        sceHmd2SetVibration(g.hmd, strength < 0 ? 0 : strength > 25 ? 25 : strength);
}

/* Where a library bound by export offsets is loaded and whose table it
 * matched (fw 1360 for 13.60); 0 if it was not bound that way. */
uintptr_t app_vr_lib_base(const char *lib, int *fw)
{
    (void)lib;
    if (fw)
        *fw = 0;
    return 0;
}

/* Hand tracking's camera opens, as libSceVrHand makes them (both are
 * idempotent): which one fails, and how. */
static void camera_slots_bind(void)
{
    s_hand_image.open = s_ar_image.open = sceHmd2InternalImageOpenBySlot;
    s_hand_image.stop = s_ar_image.stop = sceHmd2InternalImageStopBySlot;
    s_hand_image.close = s_ar_image.close = sceHmd2InternalImageCloseBySlot;
    s_hand_led.open = sceHmd2InternalLedDetectorOpenBySlot;
    s_hand_led.stop = sceHmd2InternalLedDetectorStopBySlot;
    s_hand_led.close = sceHmd2InternalLedDetectorCloseBySlot;
}

int app_vr_camera_probe(void)
{
    camera_slots_bind();
    if (!app_camera_slot_supported(&s_hand_image) ||
        !app_camera_slot_supported(&s_hand_led))
        return -1;
    int rc = app_camera_slot_open(&s_hand_image);
    if (!rc)
        rc = app_camera_slot_open(&s_hand_led);
    if (rc)
        app_vr_camera_release();
    return rc;
}

int app_vr_camera_release(void)
{
    /* libSceVrHand has already stopped/finalized at this boundary. These
     * owned slots are independent of the tracker's image slot 1. */
    const int image = app_camera_slot_release(&s_hand_image);
    const int led = app_camera_slot_release(&s_hand_led);
    return image ? image : led;
}

int app_vr_port(void)
{
    return g.active ? g.vh : -1;
}

void app_vr_head_dir(float *yaw, float *pitch)
{
    if (yaw) *yaw = g.head_yaw;
    if (pitch) *pitch = g.head_pitch;
}

/* The TV shows what the headset shows (Hmd2's mirror), the way Horizon Call
 * of the Mountain sets it up: option {1}, then its work and display memory. */
static int s_mirror_want, s_mirror_on;
static void *s_mirror_work, *s_mirror_disp;

static void mirror_apply(void)
{
    if (!g.loaded || s_mirror_want == s_mirror_on)
        return;
    if (s_mirror_want) {
        if (!s_mirror_work) {
            SizeAlign w = sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign();
            SizeAlign d = sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign();
            s_mirror_work = direct_alloc(w.size, w.align > 0x10000 ? w.align : 0x10000);
            s_mirror_disp = direct_alloc(d.size, d.align > 0x10000 ? d.align : 0x10000);
            eng_bt("vr: mirror memory work 0x%lx display 0x%lx", (long)w.size, (long)d.size);
        }
        if (!s_mirror_work || !s_mirror_disp)
            return;
        uint32_t opt[8] = {1, 0, 0, 0, 0, 0, 0, 0};
        int r1 = sceHmd2ReprojectionSetMirroringOption(opt);
        void *param[2] = {s_mirror_work, s_mirror_disp};
        int r2 = sceHmd2ReprojectionEnableMirroring(param);
        eng_bt("vr: TV mirror on: option 0x%08x enable 0x%08x", r1, r2);
        s_mirror_on = r2 == 0;
    } else {
        int r = sceHmd2ReprojectionDisableMirroring();
        eng_bt("vr: TV mirror off: 0x%08x", r);
        s_mirror_on = 0;
    }
}

void app_vr_set_mirror(int on)
{
    s_mirror_want = on != 0;
    mirror_apply();
}

int app_vr_mirror_on(void)
{
    return s_mirror_on;
}

int app_vr_worn(void)
{
    if (!g.loaded)
        return 1;
    const uint64_t now = sceKernelGetProcessTime();
    if (now - g.worn_checked >= 200000) {
        g.worn_checked = now;
        uint8_t info[256];
        memset(info, 0, sizeof info);
        if (sceHmd2GetDeviceInformation(info) == 0) {
            /* (byte 20: the headset on a head; any byte's change logged) */
            if (g.info_have && memcmp(info, g.info_last, sizeof info)) {
                char line[512];
                int n = 0;
                for (int i = 0; i < (int)sizeof info && n < (int)sizeof line - 24; i++)
                    if (info[i] != g.info_last[i])
                        n += snprintf(line + n, sizeof line - (size_t)n, " [%d] %u->%u", i, g.info_last[i], info[i]);
                eng_bt("vr: device info changed:%s", line);
            }
            memcpy(g.info_last, info, sizeof info);
            g.info_have = 1;
            uint8_t st[256];
            memset(st, 0, sizeof st);
            if (sceSystemServiceGetStatus(st) == 0) {
                if (g.sys_have && memcmp(st + 4, g.sys_last + 4, 28)) {
                    char line[256];
                    int n = 0;
                    for (int i = 4; i < 32 && n < (int)sizeof line - 24; i++)
                        if (st[i] != g.sys_last[i])
                            n += snprintf(line + n, sizeof line - (size_t)n, " [%d] %u->%u", i, g.sys_last[i], st[i]);
                    eng_bt("vr: system status changed:%s", line);
                }
                memcpy(g.sys_last, st, sizeof st);
                g.sys_have = 1;
                g.ui_overlaid = st[4] != 0 || st[5] != 0;
                g.out_of_area = st[8] != 0;
            }
            const int w = info[20] != 0;
            if (w != g.worn)
                eng_bt("vr: headset %s", w ? "put on" : "taken off");
            g.worn = w;
        }
    }
    return g.worn;
}

int app_vr_system_screen(void)
{
    (void)app_vr_worn();                         /* (polls both, at most five times a second) */
    return g.out_of_area || g.ui_overlaid;
}

/* Another system library (hand tracking; ShellCoreUtil's exit): loaded from the
 * sandbox's common/lib and bound by this firmware's export offsets. */
int app_vr_bind(const char *lib, const char *const *names, void **slots, int n)
{
    (void)lib; (void)names; (void)slots; (void)n;
    return -1;
}

/* The modules load through the sandbox's /<random word>/common/lib path, so
 * this has to run before the process is given the real root. */
#define BIND_FAKE(ret, name, args) name = fan_##name;
int app_vr_preload(void)
{
    HMD2_FUNCS(BIND_FAKE)
    VRTRACKER2_FUNCS(BIND_FAKE)
    return 0;
}

static int setup(int user_id)
{
    if (g.loaded)
        return 0;
    if (g.failed)
        return -1;
    g.failed = 1;
    if (app_vr_preload() != 0)
        return -1;

    uint8_t init[16] = {0};
    int rc = sceHmd2Initialize(init);
    eng_bt("vr: sceHmd2Initialize -> 0x%08x", rc);
    if (rc != 0)
        return -1;
    float fov[16];
    memset(fov, 0, sizeof fov);
    rc = sceHmd2GetFieldOfViewWithoutHandle(fov);
    memcpy(g.fov, fov, sizeof g.fov);
    eng_bt("vr: FOV rc 0x%08x out %.4f in %.4f top %.4f bottom %.4f", rc, (double)fov[0],
           (double)fov[1], (double)fov[2], (double)fov[3]);
    if (rc != 0 || g.fov[0] <= 0.0f || g.fov[2] <= 0.0f)
        return -1;
    g.hmd = sceHmd2Open(user_id, 0, 0, NULL);
    uint8_t info[64];
    memset(info, 0, sizeof info);
    rc = sceHmd2GetDeviceInformation(info);
    eng_bt("vr: sceHmd2Open -> 0x%08x; device status %u worn %u lens %u mm", g.hmd,
           *(uint32_t *)info, info[20], info[21]);
    if (g.hmd < 0)
        return -1;

    /* Tracker (profile 0, the only one open to apps). */
    uint32_t qparam[8] = {0x20, 0};
    uint32_t qout[8] = {0};
    if (sceVrTracker2QueryMemory(qparam, qout) != 0)
        return -1;
    void *twork = direct_alloc(qout[1], qout[2] > 0x10000 ? qout[2] : 0x10000);
    if (!twork)
        return -1;
    uint8_t ip[0x48];
    memset(ip, 0, sizeof ip);
    *(uint32_t *)(ip + 0x00) = 0x48;
    *(int32_t *)(ip + 0x08) = 700;
    *(int32_t *)(ip + 0x0c) = 700;
    *(uint64_t *)(ip + 0x10) = 0x1f00;
    *(uint64_t *)(ip + 0x18) = 0x1f00;
    *(void **)(ip + 0x20) = twork;
    *(uint32_t *)(ip + 0x28) = qout[1];
    *(uint32_t *)(ip + 0x2c) = qout[2];
    memcpy(s_tracker_params, ip, sizeof s_tracker_params);
    rc = sceVrTracker2Initialize(ip);
    s_tracker_initialized = rc == 0;
    int rc2 = rc == 0 ? sceVrTracker2RegisterDevice(0, g.hmd) : -1;
    s_tracker_registered = rc2 == 0;
    eng_bt("vr: tracker init 0x%08x register 0x%08x", rc, rc2);
    if (rc != 0 || rc2 != 0) {
        if (s_tracker_initialized && sceVrTracker2Finalize() == 0)
            s_tracker_initialized = 0;
        return -1;
    }

    passthrough_bind();

    /* Reprojection (once per process). */
    SizeAlign wb = sceHmd2ReprojectionQueryBufferSizeAlign();
    SizeAlign db = sceHmd2ReprojectionQueryDisplayBufferSizeAlign();
    void *work = direct_alloc(wb.size, 0x10000);
    void *disp = direct_alloc(db.size, 0x10000);
    if (!work || !disp)
        return -1;
    uint8_t rp[72];
    memset(rp, 0, sizeof rp);
    *(void **)(rp + 0x00) = work;
    *(void **)(rp + 0x08) = disp;
    *(uint32_t *)(rp + 0x10) = 256;
    *(int32_t *)(rp + 0x14) = 0x1f00;
    *(uint32_t *)(rp + 0x18) = 1;
    rc = sceHmd2ReprojectionInitialize(rp, NULL);
    eng_bt("vr: sceHmd2ReprojectionInitialize -> 0x%08x", rc);
    if (rc != 0)
        return -1;
    g.loaded = 1;
    g.failed = 0;
    return 0;
}

/* Tracker pose at `time`: device position + quat, eye quats (x,y,z,w). */
static int pose_quat_valid(const float *q)
{
    float n = 0;
    for (int i = 0; i < 4; i++) {
        if (!isfinite(q[i])) return 0;
        n += q[i] * q[i];
    }
    return n > .8f && n < 1.2f;
}

static int pose(uint64_t time, float dp[3], float dq[4], float lq[4], float rq[4])
{
    if (!s_tracker_registered || sceKernelGetProcessTime() < g.pose_ready_after)
        return 0;
    static uint8_t res[0x400];
    uint8_t gp[0x20];
    memset(gp, 0, sizeof gp);
    *(uint32_t *)(gp + 0x00) = 0x20;
    *(int32_t *)(gp + 0x04) = g.hmd;
    *(uint64_t *)(gp + 0x10) = time;
    memset(res, 0, sizeof res);
    if (sceVrTracker2GetResult(gp, res) != 0)
        return 0;
    if (!*(uint32_t *)(res + 4) ||
        !pose_quat_valid((const float *)(res + 0x70)) ||
        (lq && !pose_quat_valid((const float *)(res + 0xb0))) ||
        (rq && !pose_quat_valid((const float *)(res + 0xf0))))
        return 0;
    for (int i = 0; i < 3; i++)
        if (!isfinite(((float *)(res + 0x60))[i])) return 0;
    memcpy(dp, res + 0x60, 12);
    memcpy(dq, res + 0x70, 16);
    if (lq)
        memcpy(lq, res + 0xb0, 16);
    if (rq)
        memcpy(rq, res + 0xf0, 16);
    return 1;
}

static void qmul(const float a[4], const float b[4], float o[4])
{
    float r[4] = {
        a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
        a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
        a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
        a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2],
    };
    memcpy(o, r, sizeof r);
}

/* yaw_q from the recentred front and the turn by hand: the picture's front at Ry(-yaw) Rx(pitch) of
 * the recentred space (yaw clockwise, pitch up, its horizon level), so video space is that turned
 * back, Rx(-pitch) Ry(yaw), after the recentring. */
static void turn_apply(void)
{
    if (!g.turn_on || (g.turn_yaw == 0.0f && g.turn_pitch == 0.0f)) {
        memcpy(g.yaw_q, g.base_q, sizeof g.yaw_q);
        return;
    }
    const float y = g.turn_yaw * (3.14159265f / 180.0f), p = g.turn_pitch * (3.14159265f / 180.0f);
    const float unpitch[4] = {-sinf(p * 0.5f), 0.0f, 0.0f, cosf(p * 0.5f)};
    const float unyaw[4] = {0.0f, sinf(y * 0.5f), 0.0f, cosf(y * 0.5f)};
    float t[4];
    qmul(unpitch, unyaw, t);
    qmul(t, g.base_q, g.yaw_q);
}

static float pose_yaw_degrees(const float q[4])
{
    const float fx = -2 * (q[0] * q[2] + q[1] * q[3]);
    const float fz = -(1 - 2 * (q[0] * q[0] + q[1] * q[1]));
    return atan2f(fx, -fz) * 57.29578f;
}

static float yaw_diff_degrees(float a, float b)
{
    float d = a - b;
    while (d > 180.0f) d -= 360.0f;
    while (d < -180.0f) d += 360.0f;
    return d;
}

#define BLANK_LIVE_US 100000        /* camera tracker: steady this long, then shown */
#define BLANK_MAX_US 4000000        /* never black longer than this */

static void centre_on(const float dq[4]);

static void blank_begin(void)
{
    const uint64_t now = sceKernelGetProcessTime();
    memcpy(g.held_q, g.qd, sizeof g.held_q);
    g.blanking = 1;
    g.blank_started = now;
    g.blank_deadline = now + BLANK_MAX_US;
    g.live_since = 0;
    g.blank_trace_next = 0;
    g.new_origin = 0;
}

static void blank_end(const char *why, const float q[4])
{
    g.blanking = 0;
    g.new_origin = 0;
    eng_bt("vr: tracker transition shown after %u ms (%s) yaw %.2f held %.2f",
           (unsigned)((sceKernelGetProcessTime() - g.blank_started) / 1000), why,
           q ? (double)pose_yaw_degrees(q) : 0.0, (double)pose_yaw_degrees(g.held_q));
}

/* A restarted tracker is a new world: no heading from before the restart can
 * be waited for (console 2026-12-10: AR started with the head 78 and 124
 * degrees from the old zero, stayed black, then jumped). The viewer is the
 * zero: once the new poses hold still, the picture is centred on where they
 * look. Without our camera the tracker first reports an IMU-only heading,
 * wrong until about 2 s, so that is sat out first. */
#define BLANK_STEADY_DEG 5.0f
#define BLANK_IMU_US 2200000        /* no camera: nothing is believed before this */
#define BLANK_SETTLE_US 300000      /* ... and it holds still this long */
static int blank_new_origin(const float q[4], uint64_t now)
{
    const int imu_first = g.new_origin == 2;
    const float yaw = pose_yaw_degrees(q);
    if (!g.live_since || fabsf(yaw_diff_degrees(yaw, g.live_yaw)) > BLANK_STEADY_DEG) {
        g.live_since = now;
        g.live_yaw = yaw;
    }
    if (now < g.blank_deadline &&
        (now - g.live_since < (imu_first ? BLANK_SETTLE_US : BLANK_LIVE_US) ||
         (imu_first && now - g.blank_started < BLANK_IMU_US)))
        return 0;
    blank_end(now >= g.blank_deadline ? "deadline, centred" : "centred on the viewer", q);
    g.library_saved = 0;      /* a place in the old world would be somewhere to go looking */
    g.reinit_centred = 1;
    centre_on(q);
    return 1;
}

/* While blanking: may this valid tracker pose be drawn? Only the restarted
 * tracker's; after BLANK_MAX_US regardless. */
static int blank_accept(const float q[4])
{
    if (!g.blanking)
        return 1;
    const uint64_t now = sceKernelGetProcessTime();
    if (now >= g.blank_trace_next) {
        g.blank_trace_next = now + 100000;
        eng_bt("vr: tracker transition %u ms yaw %.2f held %.2f",
               (unsigned)((now - g.blank_started) / 1000), (double)pose_yaw_degrees(q),
               (double)pose_yaw_degrees(g.held_q));
    }
    if (g.new_origin)
        return blank_new_origin(q, now);
    if (now >= g.blank_deadline) {
        blank_end("deadline", q);
        return 1;
    }
    return 0;
}

int app_vr_take_reinit_centred(void)
{
    const int centred = g.reinit_centred;
    g.reinit_centred = 0;
    return centred;
}

/* Hold the last coherent pair through untracked/default output. A returned
 * pose is NOT evidence of a changed world origin: it may be startup data or
 * real head motion. Only explicit recenter/library restore changes base_q. */
static int view_pose(uint64_t time, float lq[4], float rq[4])
{
    float p[3], q[4], left[4], right[4];
    const int got = pose(time, p, q, left, right);
    if (!got && g.blanking) {
        g.live_since = 0;             /* (agreement must be continuous, from the new tracker) */
        if (sceKernelGetProcessTime() >= g.blank_deadline)
            blank_end("deadline, untracked", NULL);
    }
    if (!got || !blank_accept(q)) {
        qmul(g.qd, g.qrel, lq);
        memcpy(rq, lq, 4 * sizeof(float));
        return 0;
    }
    memcpy(g.pd, p, sizeof p);
    memcpy(g.qd, q, sizeof q);
    memcpy(lq, left, sizeof left);
    memcpy(rq, right, sizeof right);
    if (g.pose_trace_started && g.pose_trace_index < 4) {
        static const uint64_t samples[] = {250000, 500000, 1000000, 2000000};
        const uint64_t elapsed = sceKernelGetProcessTime() - g.pose_trace_started;
        if (elapsed >= samples[g.pose_trace_index]) {
            eng_bt("vr: tracker recovery sample=%u elapsed_ms=%u raw_yaw=%.2f origin_yaw=%.2f",
                   g.pose_trace_index, (unsigned)(elapsed / 1000),
                   (double)pose_yaw_degrees(q), (double)pose_yaw_degrees(g.base_q));
            g.pose_trace_index++;
        }
    }
    return 1;
}

int app_vr_tracking_transition(void)
{
    return g.blanking ||
           (g.pose_ready_after && sceKernelGetProcessTime() < g.pose_ready_after + 750000);
}

void app_vr_save_library_origin(void)
{
    memcpy(g.library_base, g.base_q, sizeof g.base_q);
    g.library_saved = 1;
}

void app_vr_restore_library_origin(void)
{
    if (!g.library_saved) return;
    memcpy(g.base_q, g.library_base, sizeof g.base_q);
    g.library_saved = 0;
    turn_apply();
}

void app_vr_set_turn(float yaw, float pitch)
{
    g.turn_yaw = yaw;
    g.turn_pitch = pitch;
    turn_apply();
}

void app_vr_get_turn(float *yaw, float *pitch)
{
    if (yaw) *yaw = g.turn_yaw;
    if (pitch) *pitch = g.turn_pitch;
}

void app_vr_use_turn(int on)
{
    g.turn_on = on != 0;
    turn_apply();
}

void app_vr_recenter(void)
{
    if (g.blanking)                   /* (a restarting tracker's yaw is not the head's) */
        return;
    g.turn_yaw = g.turn_pitch = 0.0f;           /* (in front again: a turn by hand goes too) */
    turn_apply();
    if (!g.loaded)
        return;
    float dp[3], dq[4];
    if (!pose(0, dp, dq, NULL, NULL))
        return;
    centre_on(dq);
}

/* The picture in front of the tracker pose dq; a turn by hand goes. */
static void centre_on(const float dq[4])
{
    g.turn_yaw = g.turn_pitch = 0.0f;
    turn_apply();
    /* video space = yaw_q * tracker. The picture's front (-z) goes where the head looks, its yaw and its
     * pitch both (knifeowl: a pure Ry(a) left the pitch in, so looking up or lying back and recentring
     * didn't bring the picture up), but not the head's roll: yaw_q = (Ry(yaw) Rx(pitch))^-1 keeps the
     * world's left-right level, so a head tilted at the press doesn't tilt the horizon of every video
     * after it. */
    const float n = sqrtf(dq[0] * dq[0] + dq[1] * dq[1] + dq[2] * dq[2] + dq[3] * dq[3]);
    if (n < 1e-6f)
        return;
    const float x = dq[0] / n, y = dq[1] / n, z = dq[2] / n, w = dq[3] / n;
    /* forward = R(q) * (0,0,-1) */
    const float fx = -2 * (x * z + y * w), fy = -2 * (y * z - x * w), fz = -(1 - 2 * (x * x + y * y));
    const float a = atan2f(fx, -fz);                              /* Ry(a) undoes the head's yaw */
    const float p = asinf(fy < -1 ? -1 : fy > 1 ? 1 : fy);        /* the head's pitch, up positive */
    const float unpitch[4] = {-sinf(p * 0.5f), 0.0f, 0.0f, cosf(p * 0.5f)};
    const float unyaw[4] = {0.0f, sinf(a * 0.5f), 0.0f, cosf(a * 0.5f)};
    qmul(unpitch, unyaw, g.base_q);
    turn_apply();
    eng_bt("vr: recentred, yaw %.1f deg, pitch %.1f deg", (double)(a * 57.29578f), (double)(p * 57.29578f));
}

/* Hmd2 SetParam + flip, called by the engine after the frame's GPU fence. */
static void submit(void)
{
    if (!g.frame_open)
        return;
    g.frame_open = 0;
    static uint8_t lp[0x148] __attribute__((aligned(16)));
    struct { void *layers; int32_t count; int32_t pad; void *ext; } param = {lp, 1, 0, NULL};
    const uint32_t tw = 2 * EYE_W, th = EYE_H;
    float tl[4] = {g.fov[0] * OVERSCAN, g.fov[1] * OVERSCAN, g.fov[2] * OVERSCAN, g.fov[3] * OVERSCAN};
    float tr[4] = {tl[1], tl[0], tl[2], tl[3]};
    memset(lp, 0, sizeof lp);
    uint32_t *u = (uint32_t *)lp;
    u[0x00 / 4] = 0x10;
    u[0x08 / 4] = tw, u[0x0c / 4] = th, u[0x10 / 4] = tw, u[0x14 / 4] = th;
    u[0x18 / 4] = 0x92, u[0x1c / 4] = 0x00fff000, u[0x20 / 4] = 0x05500000;   /* sampler */
    u[0x28 / 4] = EYE_W, u[0x2c / 4] = EYE_H;                                   /* left half */
    u[0x38 / 4] = EYE_W, u[0x3c / 4] = EYE_H, u[0x40 / 4] = EYE_W;             /* right half */
    memcpy(lp + 0x48, tl, 16);
    memcpy(lp + 0x58, tr, 16);
    memcpy(lp + 0x68, g.pd, 12);
    memcpy(lp + 0x74, g.qd, 16);
    *(uint64_t *)(lp + 0x88) = g.t;
    *(uint64_t *)(lp + 0x90) = g.frame;
    u[0x98 / 4] = 100;
    u[0xa0 / 4] = EYE_W, u[0xa4 / 4] = EYE_H, u[0xa8 / 4] = EYE_W, u[0xac / 4] = EYE_H;
    uint64_t present_begin=sceKernelGetProcessTime();
    int r1 = sceHmd2ReprojectionSetParam((uint32_t)g.buf, g.frame, &param, NULL);
    int r2 = sceVideoOutSubmitFlip(g.vh, g.buf, 2, (int64_t)g.frame);
    ar_timing_rendered(eng_agc_vr_camera_motion_drawn());
    ar_timing_present(present_begin,sceKernelGetProcessTime(),r1,r2);
    if ((r1 || r2) && g.errors++ < 20)
        eng_bt("vr: frame %lu setparam 0x%08x flip 0x%08x", (unsigned long)g.frame, r1, r2);
    if (g.submits++ % 900 == 0 && PS5VR_DEV_TOOLS)
        eng_bt("vr: frame %lu submitted (buf %d)", (unsigned long)g.frame, g.buf);
    g.buf = (g.buf + 1) % NUM_BUFFERS;
}

int app_vr_start(const app_vr_format *fmt, int user_id)
{
    if (g.active)
        return 0;
    if (setup(user_id) != 0) {
        eng_bt("vr: headset setup failed");
        return -1;
    }
    if (app_ai_mode_enabled() && app_vr_request_camera(1) != 0)
        return -1;
    g.eye = (g.opt.eye_px >= 1024 && g.opt.eye_px <= 4096) ? ((uint32_t)g.opt.eye_px + 127u) & ~127u
                                                            : EYE_DEFAULT;
    uint32_t tsharp[NUM_BUFFERS][8];
    g.user = user_id;
    /* bits: 8, 10, or 16 = RGBA16F (HDR, experimental) */
    if (eng_agc_vr_targets(EYE_W, EYE_H, NUM_BUFFERS, tsharp,
                           g.opt.bits == 16 ? 2 : g.opt.bits != 8) != 0) {
        eng_bt("vr: eye buffers failed");
        return -1;
    }
    mirror_apply();                         /* before VR mode, as Horizon does */
    int rc = sceHmd2ReprojectionEnableVrMode(VR_MODE_120HZ);
    g.vh = sceVideoOutOpen(0xff, 32, 0, NULL);
    eng_bt("vr: EnableVrMode -> 0x%08x, VR port 0x%08x", rc, g.vh);
    if (g.vh < 0) {
        sceHmd2ReprojectionDisableVrMode();
        return -1;
    }
    vo_buffer_t bufs[NUM_BUFFERS];
    memset(bufs, 0, sizeof bufs);
    memset(g.layers, 0, sizeof g.layers);
    for (int b = 0; b < NUM_BUFFERS; b++) {
        *(uint32_t *)g.layers[b] = 0x10;                 /* same texture twice */
        memcpy(g.layers[b] + 0x04, tsharp[b], 32);
        memcpy(g.layers[b] + 0x24, tsharp[b], 32);
        g.sets[b].layers = g.layers[b];
        g.sets[b].count = 1;
        bufs[b].data = &g.sets[b];
    }
    vo_attribute_t attr;
    memset(&attr, 0, sizeof attr);
    sceVideoOutSetBufferAttribute2(&attr, 0x8000000000000000ull, 0, 2 * EYE_W, EYE_H, 0, 0, 0);
    rc = sceVideoOutRegisterBuffers2(g.vh, 0, 0, bufs, NUM_BUFFERS, &attr, 0x10, NULL);
    eng_bt("vr: RegisterBuffers2 -> 0x%08x", rc);
    if (rc == 0) {
        int c1 = sceVideoOutConfigureOutput(g.vh, VR_MODE_120HZ, NULL, NULL, 0);
        int c2 = sceHmd2ReprojectionSetRenderConfig(1, 0, 0);
        eng_bt("vr: 120 Hz output 0x%08x, half-rate render config 0x%08x", c1, c2);
    }
    if (rc != 0) {
        sceVideoOutClose(g.vh);
        g.vh = -1;
        sceHmd2ReprojectionDisableVrMode();
        return -1;
    }
    if (fmt)
        g.fmt = *fmt;
    else
        g.fmt.projection = g.fmt.stereo = 0;
    g.buf = 0;
    g.errors = 0;
    g.frame_open = 0;
    eng_agc_vr_reset_picture();
    eng_agc_vr_set_submit(submit);
    eng_agc_vr_set_timing(sceKernelGetProcessTime,ar_timing_gpu);
    /* The video's front faces the tracking space's forward (-z), which is where
     * the system's own VR interface is centred (home menu, cinematic screen).
     * No recentring on the head here: the tracker's first poses after it
     * registers are a stale default (always yaw 90.5 deg), not the head. */
    g.base_q[0] = g.base_q[1] = g.base_q[2] = 0.0f;
    g.base_q[3] = 1.0f;
    g.turn_yaw = g.turn_pitch = 0.0f;
    turn_apply();
    g.active = 1;
    g.eye_logged = 0;
    eng_bt("vr: started, projection %d stereo %d, eye %u px %d-bit, sharpen %d",
           g.fmt.projection, g.fmt.stereo, g.eye, g.opt.bits == 16 ? 16 : g.opt.bits != 8 ? 10 : 8,
           g.opt.sharpen);
    return 0;
}

void app_vr_stop(void)
{
    if (!g.active)
        return;
    app_passthrough_suspend();
    /* (while still active: black frames go out before the tracker restarts) */
    if (s_camera_wanted && app_vr_request_camera(0) != 0)
        eng_bt("AR: camera teardown failed during presentation stop");
    s_frame_us = FRAME_US;                  /* a new session starts at half rate */
    g.active = 0;
    g.frame_open = 0;
    eng_agc_vr_set_view(NULL);
    {
        static const float ident[4] = {0, 0, 0, 1};
        eng_vr_audio_set_head(ident, 0);
    }
    /* Leave VR mode first: the reprojection keeps sampling the last buffer, so
     * the buffers stay busy until it stops. */
    int rc3 = sceHmd2ReprojectionDisableVrMode();
    int rc = 0;
    for (int i = 0; i < 50; i++) {
        rc = sceVideoOutUnregisterBuffers(g.vh, 0);
        if (rc != VO_BUSY)
            break;
        sceKernelUsleep(10000);
    }
    int rc2 = sceVideoOutClose(g.vh);
    g.vh = -1;
    g.next_begin = 0;
    eng_bt("vr: stopped after %u frames (unregister 0x%08x close 0x%08x disable 0x%08x)",
           g.submits, rc, rc2, rc3);
}

/* Before the app ends: the libraries' own exit code faults on a live tracker
 * (SIGBUS in libSceVrTracker2's destructor), so take everything down first. */
void app_vr_shutdown(void)
{
    app_vr_stop();
    vr_system_shutdown();
    if (vr_hands_suspend() != 0) {
        eng_bt("AR: hand camera teardown failed; HMD teardown deferred");
        return;
    }
    if (!g.loaded)
        return;
    const int r1 = s_tracker_registered ? sceVrTracker2UnregisterDevice(g.hmd) : 0;
    const int r2 = s_tracker_initialized ? sceVrTracker2Finalize() : 0;
    s_tracker_registered = r1 ? s_tracker_registered : 0;
    if (r2) {
        eng_bt("AR: tracker finalize failed 0x%08x; HMD teardown deferred", (unsigned)r2);
        return;
    }
    s_tracker_registered = s_tracker_initialized = s_camera_wanted = 0;
    /* Slot 1 belongs to the tracker after successful initialization. Only a
     * failed pre-open still belongs to us. Never use slot-0 wrappers here. */
    const int ar_close = app_camera_slot_release(&s_ar_image);
    const int hand_close = app_vr_camera_release();
    if (ar_close || hand_close) {
        eng_bt("AR: owned slot teardown failed; HMD teardown deferred");
        return;
    }
    const int r3 = sceHmd2ReprojectionTerminate();
    const int r4 = sceHmd2Close(g.hmd);
    const int r5 = sceHmd2Terminate();
    g.loaded = 0;
    g.pose_ready_after = 0;
    g.pose_trace_started = 0;
    eng_bt("vr: shut down (tracker 0x%08x 0x%08x, reprojection 0x%08x, hmd 0x%08x 0x%08x)", r1, r2,
           r3, r4, r5);
}

static eng_agc_vr_view_t s_view;     /* the view of the frame last begun */

/* Two black frames out to Hmd2 (each its own slot), so the frame it keeps
 * re-showing while the tracker is down is black. Only with a live session. */
static void present_black(void)
{
    if (!g.active || !g.loaded)
        return;
    for (int i = 0; i < 2; i++) {
        app_vr_wait_slot();
        const int reused = g.frame_open;
        if (app_vr_begin_frame() != 0)
            return;
        if (reused) {                   /* (an open frame keeps its view: blank it) */
            s_view.blank = 1;
            eng_agc_vr_set_view(&s_view);
        }
        eng_agc_vr_draw();
        eng_agc_runtime_present();
    }
}

/* New eye buffers (their format follows the options): the session again. */
int app_vr_request_camera(int on)
{
    const int wanted = on != 0;
    if (wanted == s_camera_wanted && s_tracker_initialized)
        return 0;
    if (!g.loaded || !s_tracker_initialized)
        return -1;
    camera_slots_bind();
    if (wanted && !app_camera_slot_supported(&s_ar_image))
        return -1;                      /* unsupported firmware: no leaked open */
    if (wanted) {
        extern int vr_camera_access_prepare(void);
        if (!vr_camera_access_prepare())
            return -1;
    }
    /* Hmd2 keeps reprojecting the last submitted frame through the restart,
     * with whatever pose the tracker has: make that frame black, and stay
     * black (pose held) until the new tracker's yaw is the head's again. */
    blank_begin();
    present_black();
    app_passthrough_suspend();          /* all copied pixels/poses are stale */
    if (vr_hands_suspend() != 0) {
        blank_end("hands busy", NULL);
        return -1;
    }
    for (int side = 0; side < 2; side++) {
        if (s_ctl.registered[side])
            sceVrTracker2UnregisterDevice(s_ctl.handle[side]);
        s_ctl.registered[side] = 0;
    }
    if (s_tracker_registered)
        sceVrTracker2UnregisterDevice(g.hmd);
    s_tracker_registered = 0;
    int rc = sceVrTracker2Finalize();    /* stops/unmaps/closes tracker slot 1 */
    if (rc) {
        blank_end("finalize failed", NULL);
        /* Finalize failed: do not claim a fresh tracker, but restore the
         * existing devices so a failed AR request does not untrack normal VR. */
        s_tracker_registered = sceVrTracker2RegisterDevice(0, g.hmd) == 0;
        for (int side = 0; side < 2; side++)
            if (s_ctl.handle[side] >= 0)
                s_ctl.registered[side] =
                    sceVrTracker2RegisterDevice(side ? 1 : 2, s_ctl.handle[side]) == 0;
        return rc;
    }
    /* RegisterDevice can briefly expose the tracker's stale default yaw.
     * Do not use that sample as the new world anchor or as a stereo eye pose. */
    s_tracker_initialized = s_camera_wanted = 0;
    if (wanted)
        rc = app_camera_slot_open(&s_ar_image);  /* must precede Initialize */
    if (!rc)
        rc = sceVrTracker2Initialize(s_tracker_params);
    if (!rc) {
        s_tracker_initialized = 1;
        s_ar_image.owned = 0;            /* ownership transferred to tracker */
        s_camera_wanted = wanted;
    } else {
        /* An unsuccessful Initialize has not taken ownership. Roll back the
         * pre-open, then recover ordinary tracking without opening a camera. */
        if (!app_camera_slot_release(&s_ar_image))
            s_tracker_initialized = sceVrTracker2Initialize(s_tracker_params) == 0;
    }
    /* a new tracker, a new zero: 1 with our camera, 2 without (IMU first) */
    g.new_origin = g.blanking && s_tracker_initialized ? (s_camera_wanted ? 1 : 2) : 0;
    if (s_tracker_initialized) {
        int registered = sceVrTracker2RegisterDevice(0, g.hmd);
        s_tracker_registered = registered == 0;
        if (!rc) rc = registered;
        for (int side = 0; side < 2; side++)
            if (s_ctl.handle[side] >= 0)
                s_ctl.registered[side] =
                    sceVrTracker2RegisterDevice(side ? 1 : 2, s_ctl.handle[side]) == 0;
        passthrough_bind();              /* fresh clocks and calibration */
        g.pose_ready_after = sceKernelGetProcessTime() + 250000;
        g.pose_trace_started = sceKernelGetProcessTime();
        g.pose_trace_index = 0;
        g.eye_logged = 0;
    }
    if (rc && wanted && s_camera_wanted)
        app_vr_request_camera(0);       /* registration failed: ordinary rollback */
    eng_bt("AR: tracker camera transition requested=%d active=%d rc=0x%08x",
           wanted, s_camera_wanted, (unsigned)rc);
    return rc;
}

int app_vr_restart(void)
{
    if (!g.active)
        return -1;
    const app_vr_format f = g.fmt;
    float base[4];
    memcpy(base, g.base_q, sizeof base);
    const float yaw = g.turn_yaw, pitch = g.turn_pitch;
    const int turn = g.turn_on;
    app_vr_stop();
    const int rc = app_vr_start(&f, g.user);
    memcpy(g.base_q, base, sizeof base);
    g.turn_yaw = yaw;
    g.turn_pitch = pitch;
    g.turn_on = turn;
    turn_apply();
    return rc;
}

int app_vr_active(void)
{
    return g.active;
}

double app_vr_slot_hz(void)
{
    return 1e6 / s_frame_us;
}

/* 24 fps film on 60 Hz slots is held 2, 3, 2, 3 slots (33 and 50 ms) - the
 * judder of 3:2 pulldown. At 120 Hz each picture gets exactly 5 refreshes:
 * Hmd2 renders at full rate and every refresh is a slot. Only for such files
 * (the player asks): it doubles the projections, and 60/30 fps divide 60 Hz. */
int app_vr_set_full_rate(int on)
{
    if (!g.active)
        return -1;
    const unsigned want = on ? FRAME_US / 2 : FRAME_US;
    if (want == s_frame_us)
        return 0;
    /* The player asks every loop: after a refusal, ask again once a second,
     * not 60 times (and log only a change of answer). */
    static uint64_t s_refused_at;
    static int s_last_rc;
    const uint64_t now = sceKernelGetProcessTime();
    if (s_last_rc != 0 && now - s_refused_at < 1000000)
        return s_last_rc;
    const int rc = sceHmd2ReprojectionSetRenderConfig(on ? 0 : 1, 0, 0);
    if (rc != s_last_rc || rc == 0)
        eng_bt("vr: %s-rate render config -> 0x%08x", on ? "full" : "half", rc);
    s_last_rc = rc;
    if (rc != 0)
        s_refused_at = now;
    if (rc == 0) {
        s_frame_us = want;
        g.next_begin = 0;                   /* the new cadence starts now */
    }
    return rc;
}

void app_vr_wait_slot(void)
{
    if (!g.active)
        return;
    /* A fixed schedule, so the rate does not drift below 60 Hz; after a stall
     * it restarts from now. */
    uint64_t now = sceKernelGetProcessTime();
    if (g.next_begin > now && g.next_begin - now <= s_frame_us) {
        sceKernelUsleep((unsigned)(g.next_begin - now));
        now = g.next_begin;
    }
    g.next_begin = (g.next_begin && now < g.next_begin + s_frame_us) ? g.next_begin + s_frame_us
                                                                     : now + s_frame_us;
}

int app_vr_begin_frame(void)
{
    if (!g.active)
        return -1;
    vr_system_tick();
    if (g.frame_open)       /* the last frame was never submitted: reuse it */
        return 0;
    const uint64_t frame = g.frame + 1;
    int rc = sceHmd2ReprojectionBeginFrame(frame);
    for (int tries = 0; rc == VR_QUEUE_FULL && tries < 40; tries++) {
        sceKernelUsleep(1000);
        rc = sceHmd2ReprojectionBeginFrame(frame);
    }
    if (rc != 0) {
        if (g.errors++ < 20)
            eng_bt("vr: BeginFrame(%lu) -> 0x%08x", (unsigned long)frame, rc);
        return -1;
    }
    g.frame = frame;
    g.t = 0;
    sceHmd2ReprojectionGetPredictedDisplayTime(frame, &g.t);
    float lq[4] = {0, 0, 0, 1}, rq[4] = {0, 0, 0, 1};
    const int tracked = view_pose(g.t, lq, rq);
    if (tracked) {
        /* the eye views in the head's frame (both eyes', normalised): the gaze is
         * given in their frame, the head's turned down (5 degrees, measured) */
        const float s = lq[0] * rq[0] + lq[1] * rq[1] + lq[2] * rq[2] + lq[3] * rq[3] < 0 ? -1.0f : 1.0f;
        const float iq[4] = {-g.qd[0], -g.qd[1], -g.qd[2], g.qd[3]};
        float m[4], n = 0;
        for (int k = 0; k < 4; k++) {
            m[k] = lq[k] + s * rq[k];
            n += m[k] * m[k];
        }
        if (n > 1e-6f) {
            n = 1.0f / sqrtf(n);
            for (int k = 0; k < 4; k++)
                m[k] *= n;
            qmul(iq, m, g.qrel);
        }
        if (!g.eye_logged) {                       /* (once a session) */
            g.eye_logged = 1;
            for (int e = 0; e < 2; e++) {
                float r[4];
                qmul(iq, e ? rq : lq, r);          /* the eye in the head's frame */
                const float x = r[0], y = r[1], z = r[2], w = r[3];
                const float fx = -2 * (x * z + y * w), fy = -2 * (y * z - x * w), fz = -(1 - 2 * (x * x + y * y));
                const float roll = atan2f(2 * (w * z + x * y), 1 - 2 * (y * y + z * z));
                eng_bt("vr: %s eye view vs head: yaw %.2f pitch %.2f roll %.2f deg", e ? "right" : "left",
                       (double)(atan2f(fx, -fz) * 57.29578f), (double)(asinf(fy < -1 ? -1 : fy > 1 ? 1 : fy) * 57.29578f),
                       (double)(roll * 57.29578f));
            }
        }
    }
    qmul(g.qd, g.qrel, g.qe);                     /* (untracked too: with the head pose drawn) */
    {
        float head[4];
        qmul(g.yaw_q, g.qd, head);
        eng_vr_audio_set_head(head, tracked);     /* the sound turns with the picture */
        /* forward = R(head) * (0,0,-1): yaw clockwise, pitch up */
        const float x = head[0], y = head[1], z = head[2], w = head[3];
        const float fx = -2 * (x * z + y * w), fy = -2 * (y * z - x * w), fz = -(1 - 2 * (x * x + y * y));
        g.head_yaw = atan2f(fx, -fz) * 57.29578f;
        g.head_pitch = asinf(fy < -1 ? -1 : fy > 1 ? 1 : fy) * 57.29578f;
    }

    eng_agc_vr_view_t v;
    memset(&v, 0, sizeof v);
    v.buffer = g.buf;
    qmul(g.yaw_q, lq, v.q[0]);
    qmul(g.yaw_q, rq, v.q[1]);
    for (int i = 0; i < 4; i++) {
        v.tan[0][i] = g.fov[i] * OVERSCAN;
        v.tan[1][i] = g.fov[i] * OVERSCAN;
    }
    v.tan[1][0] = g.fov[1] * OVERSCAN;     /* right eye: in to the left, out to the right */
    v.tan[1][1] = g.fov[0] * OVERSCAN;
    v.projection = g.fmt.projection;
    v.stereo = g.fmt.stereo;
    v.screen_deg = g.opt.screen_deg > 10.0f ? g.opt.screen_deg : 70.0f;
    v.screen_dist = g.opt.screen_dist;
    v.dome_shift = g.opt.dome_shift;
    v.fisheye_deg = g.fmt.fov > 90 ? (float)g.fmt.fov : 190.0f;
    v.sharpen = g.opt.sharpen;
    v.swap = g.opt.swap;
    v.blank = g.blanking;
    /* Firmware mesh rays are tentatively in head space. Retain the actual
     * eye rotation relative to the head; never apply world yaw to passthrough. */
    const float iq[4] = {-g.qd[0],-g.qd[1],-g.qd[2],g.qd[3]};
    qmul(iq,lq,v.camera_q[0]);
    qmul(iq,rq,v.camera_q[1]);
    eng_agc_vr_set_view(&v);
    s_view = v;
    ar_timing_begin(g.frame,g.t,g.qd,lq,rq,tracked);
    app_passthrough_tick(tracked,app_vr_slot_hz(),v.projection==ENG_AGC_VR_FLAT || app_ai_mode_enabled());
    g.frame_open = 1;
    return 0;
}

#else /* !APP_VR */

int app_vr_preload(void) { return -1; }
int app_vr_start(const app_vr_format *fmt, int user_id) { (void)fmt; (void)user_id; return -1; }
void app_vr_stop(void) {}
void app_vr_shutdown(void) {}
int app_vr_restart(void) { return -1; }
int app_vr_request_camera(int on) { (void)on; return -1; }
int app_vr_tracking_transition(void) { return 0; }
int app_vr_take_reinit_centred(void) { return 0; }
void app_vr_save_library_origin(void) {}
void app_vr_restore_library_origin(void) {}
int app_vr_camera_release(void) { return 0; }
int app_vr_hdr(int allowed, int video) { (void)allowed; (void)video; return 0; }
int app_vr_hdr_on(void) { return 0; }
void app_vr_set_options(const app_vr_options *o) { (void)o; }
void app_vr_get_options(app_vr_options *o) { (void)o; }
void app_vr_set_format(const app_vr_format *f) { (void)f; }
void app_vr_get_format(app_vr_format *f) { (void)f; }
void app_vr_head_dir(float *y, float *p) { if (y) *y = 0; if (p) *p = 0; }
uint64_t app_vr_frame_time(void) { return 0; }
int app_vr_camera_probe(void) { return -1; }
uintptr_t app_vr_lib_base(const char *lib, int *fw) { (void)lib; if (fw) *fw = 0; return 0; }
int app_vr_helper_missing(void) { return 0; }
int app_vr_gaze(void *result) { (void)result; return -1; }
void app_vr_to_view(const float p[3], float out[3]) { out[0] = p[0]; out[1] = p[1]; out[2] = p[2]; }
void app_vr_vibrate(int strength) { (void)strength; }
void app_vr_controller_pulse(int side, float strength, float seconds) { (void)side; (void)strength; (void)seconds; }
int app_vr_gaze_dir(float dir[3]) { (void)dir; return 0; }
void app_vr_head_quat(float q[4]) { q[0] = q[1] = q[2] = 0; q[3] = 1; }
int app_vr_controller(int side, float pos[3], float q[4], uint32_t *buttons, float stick[2]) { (void)side; (void)pos; (void)q; (void)buttons; (void)stick; return 0; }
void app_vr_head_pose(float pos[3], float yaw_q[4]) { pos[0] = pos[1] = pos[2] = 0; yaw_q[0] = yaw_q[1] = yaw_q[2] = 0; yaw_q[3] = 1; }
int app_vr_port(void) { return -1; }
int app_vr_worn(void) { return 1; }
int app_vr_system_screen(void) { return 0; }
void app_vr_set_mirror(int on) { (void)on; }
int app_vr_mirror_on(void) { return 0; }
void app_vr_wait_slot(void) {}
double app_vr_slot_hz(void) { return 0.0; }
int app_vr_set_full_rate(int on) { (void)on; return -1; }
int app_vr_active(void) { return 0; }
int app_vr_begin_frame(void) { return -1; }
void app_vr_recenter(void) {}
void app_vr_set_turn(float yaw, float pitch) { (void)yaw; (void)pitch; }
void app_vr_get_turn(float *yaw, float *pitch) { if (yaw) *yaw = 0; if (pitch) *pitch = 0; }
void app_vr_use_turn(int on) { (void)on; }

#endif /* APP_VR */

/* -- format names (both builds: harmless, and testable on the Mac) ---------- */
/* Own case-insensitive helpers: the console does not export strcasestr. */
static int ieq(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]))
            return 0;
    return 1;
}

static int has_token(const char *s, const char *tok)
{
    /* tokens are runs of letters/digits; "360tb" also matches "360" + "tb" below */
    const size_t n = strlen(tok);
    for (const char *p = s; *p; ) {
        while (*p && !isalnum((unsigned char)*p))
            p++;
        const char *q = p;
        while (*q && isalnum((unsigned char)*q))
            q++;
        if ((size_t)(q - p) == n && ieq(p, tok, n))
            return 1;
        p = q;
    }
    return 0;
}

static int contains(const char *s, const char *sub)
{
    const size_t n = strlen(sub);
    for (; *s; s++)
        if (ieq(s, sub, n))
            return 1;
    return 0;
}

static int stereo_of(const char *s)
{
    /* frame sequential (alternating left/right frames) only when it says so:
     * the frames look like ordinary video */
    if (has_token(s, "fs") || has_token(s, "fseq") || has_token(s, "frameseq") ||
        contains(s, "framesequential") || contains(s, "frame-sequential") ||
        contains(s, "frame_sequential") || contains(s, "frame.sequential") ||
        contains(s, "frame sequential"))
        return 5;
    if (has_token(s, "tb") || has_token(s, "ou") || has_token(s, "3dv") || has_token(s, "hou") ||
        has_token(s, "fou") || has_token(s, "tab") || has_token(s, "htab") ||
        contains(s, "half-ou") || contains(s, "half.ou") || contains(s, "h-ou") ||
        contains(s, "topbottom") || contains(s, "top_bottom") || contains(s, "overunder") ||
        contains(s, "360tb") || contains(s, "180tb"))
        return 2;
    if (has_token(s, "sbs") || has_token(s, "lr") || has_token(s, "3dh") || has_token(s, "hsbs") ||
        has_token(s, "fsbs") || contains(s, "half-sbs") || contains(s, "half.sbs") ||
        contains(s, "h-sbs") ||
        contains(s, "sidebyside") || contains(s, "side_by_side") || contains(s, "360sbs") ||
        contains(s, "180sbs") || contains(s, "360lr") || contains(s, "180lr"))
        return 1;
    return 0;
}

/* A fisheye lens named in s: its field of view (degrees), or 0. "fisheye"
 * alone, or with its angle ("fisheye190", "fisheye_200"); the lenses DeoVR
 * names: MKX200 (200), MKX220 / VRCA220 (220), RF52 (Canon's dual fisheye,
 * 190). */
static int fisheye_of(const char *s)
{
    if (contains(s, "mkx220") || contains(s, "vrca220"))
        return 220;
    if (contains(s, "mkx200"))
        return 200;
    if (contains(s, "rf52"))
        return 190;
    const char *p = s;
    for (; *p; p++)
        if (ieq(p, "fisheye", 7))
            break;
    if (!*p)
        return 0;
    p += 7;
    while (*p == '_' || *p == '-' || *p == ' ')
        p++;
    int deg = 0;
    for (int n = 0; n < 3 && *p >= '0' && *p <= '9'; n++, p++)
        deg = deg * 10 + (*p - '0');
    return deg >= 120 && deg <= 270 ? deg : 190;
}

int app_vr_parse(const char *s, app_vr_format *out)
{
    if (!s || !*s || !out)
        return 0;
    app_vr_format f = {0, 0, 0};
    if ((f.fov = fisheye_of(s)) > 0)
        f.projection = 1;
    else if (contains(s, "360"))
        f.projection = 360;
    else if (contains(s, "180"))
        f.projection = 180;
    else if (contains(s, "flat") || contains(s, "screen") || contains(s, "3d"))
        f.projection = 0;
    else
        return 0;
    f.stereo = stereo_of(s);
    *out = f;
    return 1;
}

void app_vr_fit_frame(app_vr_format *f, int w, int h)
{
    if (!f || w <= 0 || h <= 0 || (f->projection != 360 && f->projection != 180))
        return;
    const float a = (float)w / (float)h;
    /* frame aspect of each layout: [mono, sbs, tb] (full-size eyes; half-size
     * SBS/TB packs land on the mono shape and are handled by the name) */
    const float k360[3] = {2.0f, 4.0f, 1.0f}, k180[3] = {1.0f, 2.0f, 0.5f};
    const float *k = f->projection == 360 ? k360 : k180;
    int best = -1;
    float err = 1e9f;
    for (int i = 0; i < 3; i++) {
        const float e = a > k[i] ? a / k[i] : k[i] / a;
        if (e < err) {
            err = e;
            best = i;
        }
    }
    const int st = f->stereo >= 0 && f->stereo <= 2 ? f->stereo : 0;
    const float named = a > k[st] ? a / k[st] : k[st] / a;
    if (named <= 1.15f)                     /* the name's layout fits: keep it */
        return;
    if (err <= 1.15f) {                     /* another layout fits */
        f->stereo = best;
    } else {                                /* nothing equirect-shaped */
        f->projection = 0;
        f->stereo = 0;
    }
}

int app_vr_guess(const char *path, app_vr_format *out)
{
    if (!path || !*path || !out)
        return 0;
    /* A URL: only its file name counts (not the folders, host or query). A network folder's link
     * (smb://, nfs://, sftp://, ftp://, ftps://, dav://, davs://) is the player's own folders, as a
     * local path is: its folders count too, as they do for /data/ps5vr/videos/3D/film.mkv, but not its
     * user, password or host (srk2k6, pull request 14: a 3D file played flat from a network folder
     * and in 3D from the console's own storage). */
    char base[512];
    const char *name = path;
    const char *sep = strstr(path, "://");
    static const char *const k_folders[] = {"smb", "nfs", "sftp", "ftp", "ftps", "dav", "davs"};
    int folder_link = 0;
    for (size_t i = 0; sep && i < sizeof k_folders / sizeof *k_folders; i++)
        if ((size_t)(sep - path) == strlen(k_folders[i]) && ieq(path, k_folders[i], strlen(k_folders[i])))
            folder_link = 1;
    const char *after_host = folder_link ? strchr(sep + 3, '/') : NULL;
    if (after_host) {
        /* the path after the host, %-decoded (names keep %, # and ? escaped), the query cut off */
        size_t n = 0;
        for (const char *c = after_host; *c && *c != '?' && n < sizeof base - 1; c++) {
            if (c[0] == '%' && isxdigit((unsigned char)c[1]) && isxdigit((unsigned char)c[2])) {
#define HEXV(h) (isdigit((unsigned char)(h)) ? (h) - '0' : tolower((unsigned char)(h)) - 'a' + 10)
                base[n++] = (char)(HEXV(c[1]) * 16 + HEXV(c[2]));
#undef HEXV
                c += 2;
            } else {
                base[n++] = *c;
            }
        }
        base[n] = 0;
        name = base;
    } else if (sep) {
        size_t n = strcspn(path, "?#");
        const char *end = path + n, *b = end;
        while (b > path && b[-1] != '/')
            b--;
        n = (size_t)(end - b) < sizeof base - 1 ? (size_t)(end - b) : sizeof base - 1;
        memcpy(base, b, n);
        base[n] = 0;
        name = base;
    }
    app_vr_format f = {0, 0, 0};
    if ((f.fov = fisheye_of(name)) > 0) {
        f.projection = 1;                /* a fisheye lens named: stereo side by side unless it says */
        f.stereo = stereo_of(name);
        if (f.stereo == 0 && !has_token(name, "mono"))
            f.stereo = 1;
        *out = f;
        return 1;
    }
    if (has_token(name, "360") || has_token(name, "vr360") || contains(name, "360tb") ||
        contains(name, "360sbs") || contains(name, "360lr") || contains(name, "_360_"))
        f.projection = 360;
    else if (has_token(name, "180") || has_token(name, "vr180") || contains(name, "180sbs") ||
             contains(name, "180lr") || contains(name, "180x180"))
        f.projection = 180;
    else if (has_token(name, "oculusrift") || has_token(name, "oculus") || has_token(name, "gearvr") ||
             has_token(name, "psvr") || has_token(name, "vr") || has_token(name, "3dvr"))
        f.projection = 180;      /* VR releases named for a headset are 180 SBS */
    else if (has_token(name, "3d") || stereo_of(name)) {
        f.projection = 0;        /* a 3D movie: flat screen, side by side unless it says */
        f.stereo = stereo_of(name);
        if (!f.stereo)
            f.stereo = 1;
        *out = f;
        return 1;
    } else
        return 0;
    f.stereo = stereo_of(name);
    if (f.projection == 180 && f.stereo == 0 && !has_token(name, "mono"))
        f.stereo = 1;            /* 180 video is stereo side by side unless it says */
    *out = f;
    return 1;
}
