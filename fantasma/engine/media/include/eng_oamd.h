/*
 * eng_oamd - Dolby object audio metadata (OAMD, ETSI TS 103 420 clause 5):
 * where each Atmos object is, how loud, how wide, block by block.
 *
 * The same object_audio_metadata_payload() rides in E-AC-3 (EMDF payload 11,
 * eng_joc) and in TrueHD (the EVO frames of the access unit, eng_truehd); both
 * hand it out raw and this one parser reads it. Only the object element is
 * read - trim, headphone and description elements are skipped by length.
 *
 * Ported from harletty-bridge's eac3 crate (metadata.rs, Apache-2.0,
 * Rainbaby), with differential positions resolved as the oamd crate does
 * (github.com/harletty/oamd, Apache-2.0): a delta moves the object from its
 * previous block's (clamped) position.
 */
#ifndef ENG_OAMD_H
#define ENG_OAMD_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ENG_OAMD_MAX_OBJECTS 32     /* more in a payload than this: the rest are read and dropped */
#define ENG_OAMD_MAX_BLOCKS   8     /* num_obj_info_blocks is 3 bits + 1 */

/* Bed speakers, in the bitstream's own order (TS 103 420 table 12 / harletty's
 * BED_CHANNELS). */
enum {
    ENG_OAMD_SPK_L, ENG_OAMD_SPK_R, ENG_OAMD_SPK_C, ENG_OAMD_SPK_LFE,
    ENG_OAMD_SPK_LS, ENG_OAMD_SPK_RS,           /* side surrounds */
    ENG_OAMD_SPK_LRS, ENG_OAMD_SPK_RRS,         /* rear surrounds */
    ENG_OAMD_SPK_TFL, ENG_OAMD_SPK_TFR,
    ENG_OAMD_SPK_TSL, ENG_OAMD_SPK_TSR,         /* top middle */
    ENG_OAMD_SPK_TRL, ENG_OAMD_SPK_TRR,
    ENG_OAMD_SPK_LW, ENG_OAMD_SPK_RW,
    ENG_OAMD_SPK_LFE2,
    ENG_OAMD_SPK_COUNT,
    ENG_OAMD_SPK_NONE = -1                       /* an ISF object, or a dynamic one */
};

/* One object as of one block: the state the stream has given it by then (a
 * block that does not restate a property keeps the previous one). */
typedef struct {
    float x, y, z;          /* the room: x 0 left wall .. 1 right, y 0 front (screen) .. 1
                               back, z 0 ear level .. 1 ceiling (down to -1 below) */
    float gain;             /* linear; 0 for an inactive object */
    float size;             /* extent 0 (a point) .. 1 (the whole room), the largest axis */
    uint8_t active;
    uint8_t screen;         /* screen anchored (played as a room position) */
} eng_oamd_object;

typedef struct {
    int offset;             /* samples after the payload's own time base the update starts */
    int ramp;               /* samples it takes to get there (0: at once) */
    eng_oamd_object obj[ENG_OAMD_MAX_OBJECTS];
} eng_oamd_block;

typedef struct {
    int object_count;       /* objects in the payload (capped at ENG_OAMD_MAX_OBJECTS) */
    int bed_objects;        /* the first ones: beds and ISF, played at a speaker */
    int8_t speaker[ENG_OAMD_MAX_OBJECTS];   /* bed objects: ENG_OAMD_SPK_*; else _NONE */
    int nblocks;            /* 0: the payload had no object element (nothing to apply) */
    eng_oamd_block block[ENG_OAMD_MAX_BLOCKS];
} eng_oamd;

/* What carries from one payload to the next (an object that is not restated
 * keeps its last state). Zero it, or eng_oamd_reset, at a seek. */
typedef struct {
    int object_count;
    eng_oamd_object obj[ENG_OAMD_MAX_OBJECTS];
    int8_t valid;
} eng_oamd_state;

void eng_oamd_reset(eng_oamd_state *st);

/* Parse one payload. Returns 0, or < 0 when it is malformed (out->nblocks is
 * 0 then, and st is left as it was). */
int eng_oamd_parse(eng_oamd_state *st, const uint8_t *data, int len, eng_oamd *out);

#ifdef __cplusplus
}
#endif

#endif
