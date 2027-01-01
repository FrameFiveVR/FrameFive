/*
 * eng_joc - Dolby Atmos objects from Dolby Digital Plus (E-AC-3 + JOC).
 *
 * An Atmos E-AC-3 stream is a normal 5.1 (or 7.1) core, the downmix of all
 * its objects, plus Joint Object Coding parameters: per object and per band,
 * how to unmix it from the core. FFmpeg decodes the core; this rebuilds up to
 * 16 dynamic objects from it in a 64-band complex QMF domain (ETSI TS 103 420).
 * The parameters and the objects' positions (OAMD) travel in an EMDF
 * container inside the syncframe's skip fields - found here by reading the
 * packet itself, so FFmpeg needs no patch.
 *
 * Ported from harletty-bridge's eac3 crate (github.com/harletty/harletty-bridge,
 * eac3/, Apache-2.0, Rainbaby): the EMDF container, the JOC payload and its
 * Huffman tables, the reconstruction and the QMF bank. Plain C, no FFmpeg:
 * the host tests run it on the Mac.
 *
 * The core must be decoded with FFmpeg's drc_scale = 0: the objects are
 * rebuilt from the uncompressed core.
 */
#ifndef ENG_JOC_H
#define ENG_JOC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ENG_JOC_MAX_OBJECTS 16
#define ENG_JOC_MAX_OAMD     4
/* The objects trail the core by the QMF bank's analysis-to-synthesis delay
 * (12 ms at 48 kHz); the LFE eng_joc_process hands out is held back by the
 * same, so everything it outputs is on one clock. */
#define ENG_JOC_LATENCY    577

typedef struct eng_joc eng_joc;

typedef struct {
    int nsamples;                             /* per channel */
    int nobjects;                             /* dynamic objects (OAMD order, after its bed
                                                 objects) */
    const float *obj[ENG_JOC_MAX_OBJECTS];    /* owned, valid until the next call */
    const float *lfe;                         /* the core's LFE, delayed ENG_JOC_LATENCY; NULL
                                                 when the core has none */
    int noamd;
    struct {
        const uint8_t *data;                  /* the OAMD payload (EMDF payload id 11),
                                                 copied byte-aligned; owned */
        int len;                              /* bytes */
        int sample;                           /* where its timing counts from, in this call's
                                                 output: the payload's EMDF sample offset plus
                                                 the core's own block of latency plus
                                                 ENG_JOC_LATENCY (harletty's
                                                 OAMD_LATENCY_SAMPLES, 833, + smploffst) */
    } oamd[ENG_JOC_MAX_OAMD];
} eng_joc_out;

eng_joc *eng_joc_create(void);
void eng_joc_destroy(eng_joc *j);
/* Forget the stream (a seek, a gap): filter banks, delay lines, the
 * parameters the next frame would interpolate from. */
void eng_joc_reset(eng_joc *j);

/* Is there a JOC payload in this packet? (A cheap check for the caller to
 * decide, at the first packets, whether to go the object route at all.) */
int eng_joc_packet_has_objects(const uint8_t *pkt, int size);

/*
 * One access unit: the demuxed E-AC-3 packet (an independent syncframe, plus
 * any dependent ones after it) and FFmpeg's decode of it, planar float, `nch`
 * channels whose positions are `chan[i]` (FFmpeg's enum AVChannel values:
 * AV_CHAN_FRONT_LEFT 0, FRONT_RIGHT 1, FRONT_CENTER 2, LOW_FREQUENCY 3,
 * BACK_LEFT 4, BACK_RIGHT 5, SIDE_LEFT 9, SIDE_RIGHT 10, TOP_FRONT_LEFT 12,
 * TOP_FRONT_RIGHT 14, ...), nsamples each.
 *
 * Returns 1 with the objects in *out, 0 when this access unit carries no JOC
 * (the caller plays the core as it is - out is left empty), < 0 on an error
 * (the state is reset; the caller plays the core).
 */
int eng_joc_process(eng_joc *j, const uint8_t *pkt, int size,
                    const float *const *core, const int *chan, int nch, int nsamples,
                    eng_joc_out *out);

#ifdef __cplusplus
}
#endif

#endif
