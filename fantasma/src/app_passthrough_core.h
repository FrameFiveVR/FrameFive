#pragma once
#include <stdint.h>
#include <stddef.h>
#define AR_W 640u
#define AR_H 640u
#define AR_PITCH (AR_W * 2u)
#define AR_BYTES (AR_PITCH * AR_H)
/* Firmware 13.60 descriptor; selector is an output as well as a request. */
typedef struct ar_frame {
    uint32_t selector, id, timestamp, width, height, pitch;
    const uint8_t *pixels;
    int32_t buffer_index;
} ar_frame;
typedef int (*ar_acquire_fn)(uint32_t, void *);
typedef int (*ar_release_fn)(const void *);
enum { AR_NEW = 1, AR_DUPLICATE = 0, AR_UNAVAILABLE = -1, AR_INVALID = -2, AR_MISMATCH = -3, AR_RELEASE = -4 };
typedef struct ar_sample {
    int acquire_rc[2], release_rc[2];
    uint32_t id, timestamp;
} ar_sample;
/* All successful acquisitions are released on EVERY exit, including a partial pair. */
int ar_copy_pair(ar_acquire_fn acquire, ar_release_fn release, uint8_t *out,
                 int have_previous, uint32_t previous, ar_sample *sample);
/* Decode one packed firmware vertex, rejecting malformed rays. */
int ar_decode_vertex(const int16_t packed[6], float ray[3], float uv[2][2]);

enum { AR_OFF=0, AR_MESH=1, AR_MESH_SWAP=2, AR_RAW=3, AR_RAW_SWAP=4,
       AR_MONO0=5, AR_MONO1=6, AR_RECTIFIED_2M=7, AR_MODE_COUNT=8, AR_UI_MODE_COUNT=4 };
int ar_next_mode(int mode,int direction);
int ar_mode_raw(int mode);
