#pragma once
/*
 * app_ai_mask - the bounded native ASVR worker.
 *
 * The player owns the selected SLR descriptor and the displayed source PTS.
 * This service fetches/decodes only the selected mask, caches a few packed
 * frames by generation and frame index, and lends one immutable frame at a
 * time to the renderer.  No network, crypto or decompression runs on the
 * render thread.
 */
#include <stddef.h>
#include <stdint.h>

#define AR_AI_MAX_FILE (256u * 1024u * 1024u)
/* About half a second at 60 fps, so one bounded HTTP range/RTT can complete
 * before the renderer exhausts lookahead. Packed v4 cache storage is 8 MiB. */
#define AR_AI_CACHE_FRAMES 32u

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ar_ai_source {
    uint64_t session_generation;
    uint8_t scene_id[4];
    char version[32];
    char url[2048];
    char filename[256];
    uint32_t fps_num, fps_den;     /* rational mask FPS */
    int offset_frames;             /* base + diagnostic offset, mask frames */
    int dedicated_pov_file;        /* separate cache identity from the regular asset */
    uint8_t layer_ids[16];
    size_t layer_count;            /* 0 = all layers */
    int projection;                /* ENG_AGC_VR_180 / _FISHEYE */
    int stereo;                    /* ENG_AGC_VR_* */
    int layout;                    /* 1 = mask follows the full video UV */
} ar_ai_source;

/* The play-request descriptor (in memory only; never persisted or logged). */
typedef struct ar_ai_request {
    int present;                   /* an SLR AR descriptor was supplied */
    int enabled;                   /* aiAlpha.enabled and a usable URL/FPS */
    int trailer;                   /* full/trailer discriminator */
    int dedicated_pov_file;
    uint64_t scene_id;
    char version[32];
    char url[2048];
    char filename[256];
    uint32_t fps_num, fps_den;
    int projection, stereo;
    uint8_t layer_ids[16];
    size_t layer_count;
    char reason[96];               /* concrete unavailable reason, no secrets */
} ar_ai_request;

typedef struct ar_ai_frame {
    uint64_t generation;
    uint64_t lease;
    uint32_t index;
    const uint8_t *bits;           /* owned by the cache until release */
    uint32_t width, height, stride;
} ar_ai_frame;

typedef enum ar_ai_state {
    AR_AI_OFF = 0,
    AR_AI_LOADING_METADATA,
    AR_AI_LOADING_MASK,
    AR_AI_WAITING_CAMERA,
    AR_AI_ACTIVE,
    AR_AI_UNAVAILABLE,
} ar_ai_state;

typedef enum ar_ai_mask_state {
    AR_AI_MASK_CLOSED = 0,
    AR_AI_MASK_LOADING,
    AR_AI_MASK_READY,
    AR_AI_MASK_FAILED,
} ar_ai_mask_state;

typedef enum ar_ai_error {
    AR_AI_ERR_NONE = 0,
    AR_AI_ERR_MISSING_METADATA,
    AR_AI_ERR_UNSUPPORTED,
    AR_AI_ERR_BAD_RECIPE,
    AR_AI_ERR_SIZE,
    AR_AI_ERR_MALFORMED,
    AR_AI_ERR_TIMEOUT,
    AR_AI_ERR_ACCESS,
    AR_AI_ERR_CANCELLED,
    AR_AI_ERR_DECODE,
} ar_ai_error;

/* Test seam: the real fetcher is app_ai_mask_fetch.cpp; host tests install a
 * deterministic in-memory fetcher instead. */
typedef int (*ar_ai_fetch_fn)(const char *url, void *user, uint8_t **out,
                              size_t *out_size, char *err, size_t err_cap);
/* Production adapter and its host-only weak fallback must have identical C
 * linkage, or the worker calls the fallback even when the real HTTP object
 * is linked into the console build. */
int ar_ai_http_fetch(const char *url, void *user, uint8_t **out,
                     size_t *out_size, char *err, size_t err_cap);
void ar_ai_mask_set_fetcher(ar_ai_fetch_fn fn, void *user);
/* Bounded range adapter; a successful reply must be exactly the requested
 * offset (short only at EOF) and report the real complete object size. */
typedef int (*ar_ai_range_fetch_fn)(const char *url, void *user, uint64_t offset,
                                   size_t count, uint8_t **out, size_t *size,
                                   uint64_t *total);
void ar_ai_mask_set_range_fetcher(ar_ai_range_fetch_fn fn, void *user);
void *ar_ai_http_range_open(void);
void ar_ai_http_range_close(void *client);
int ar_ai_http_read_range(const char *url, void *client, uint64_t offset,
                          size_t count, uint8_t **out, size_t *size, uint64_t *total);
/* Render-thread atomic hints only; no networking/waits run in this setter. */
void ar_ai_set_video_headroom(double buffered_s, int paused, int buffering);
uint64_t ar_ai_fetch_rate(void);
/* Called by the HTTP downloader's progress callback while closing. */
int  ar_ai_fetch_cancelled(void);
void ar_ai_fetch_progress(uint64_t downloaded, uint64_t total);
float ar_ai_load_progress(void);

/* Nonblocking: starts the worker and returns 0. A build-time password is used
 * without reading/creating a recipe file. Without one, legacy private-file /
 * development-environment configuration remains supported. Missing/invalid
 * configuration leaves the service unavailable while ordinary video plays. */
int ar_ai_open(const ar_ai_source *source, const char *private_recipe_path);
/* 1 = READY, 0 = PENDING, negative = unavailable/error.  A READY frame stays
 * valid until ar_ai_release(frame->lease), with its entry pinned but no
 * service mutex held across the caller's rendering work. */
int ar_ai_select(uint64_t generation, int64_t displayed_media_pts_us,
                 ar_ai_frame *out);
void ar_ai_release(uint64_t lease);
void ar_ai_seek(uint64_t new_generation);
void ar_ai_set_origin(int64_t origin_us);
void ar_ai_close(void);
ar_ai_mask_state ar_ai_get_state(void);
ar_ai_error ar_ai_get_error(void);

/* The recipe parser/decoder seam for tests: exactly one 64-hex password. */
int ar_ai_recipe_load(const char *path, uint8_t password[32]);
/* Provisioning: create an empty, app-owned 0600 file, never overwrite an
 * existing configuration. Returns 0 created, 1 already exists, -1 failed.
 * FTP can then fill this inode without replacing its app ownership. */
int ar_ai_prepare_private_recipe(const char *path);

/* One frame's packed MSB-first mask bit at (x,y) in its native mask grid. */
static inline int ar_ai_mask_bit(const ar_ai_frame *f, uint32_t x, uint32_t y)
{
    if (!f || !f->bits || x >= f->width || y >= f->height)
        return 0;
    const size_t i = (size_t)y * f->stride + (x >> 3);
    return (f->bits[i] >> (7 - (x & 7))) & 1;
}

#ifdef __cplusplus
}
#endif
