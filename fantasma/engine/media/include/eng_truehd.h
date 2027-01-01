/*
 * eng_truehd - a Dolby TrueHD (MLP, FBA sync) decoder for the Dolby Atmos
 * presentation FFmpeg cannot reach.
 *
 * A TrueHD Atmos stream carries up to four presentations: 2, 6 and 8 channels
 * (substreams 0-2, all FFmpeg's mlpdec decodes - its MAX_CHANNELS is 8, and its
 * x86 assembly bakes that stride in) and the 16-channel spatial presentation
 * of substream 3 (restart sync 0x31EC): the Atmos bed and object signals,
 * losslessly. Their positions travel as object audio metadata (OAMD) in the
 * access unit's extra data (EVO frames); this decoder hands those payloads out
 * raw, for eng_oamd_parse().
 *
 * Ported from the truehd crate (github.com/harletty/truehdd, truehd/,
 * Apache-2.0, Rainbaby), which is bit-exact with FFmpeg on the presentations
 * both decode. Plain C, no FFmpeg: the host tests run it on the Mac.
 *
 * Use it only for streams FFmpeg reports as AV_PROFILE_TRUEHD_ATMOS; every
 * other TrueHD stream stays on FFmpeg.
 */
#ifndef ENG_TRUEHD_H
#define ENG_TRUEHD_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ENG_TRUEHD_MAX_CH    16
#define ENG_TRUEHD_MAX_OAMD   8      /* OAMD payloads handed out per call */

/* Channel labels of a channel-based presentation (or of the 16-channel one
 * when it is a channel bed, e.g. 9.1.6) - the order within a presentation is
 * the decoder's, not FFmpeg's. */
enum {
    ENG_TRUEHD_L, ENG_TRUEHD_R, ENG_TRUEHD_C, ENG_TRUEHD_LFE,
    ENG_TRUEHD_LS, ENG_TRUEHD_RS,           /* side surrounds */
    ENG_TRUEHD_LB, ENG_TRUEHD_RB,           /* back surrounds */
    ENG_TRUEHD_CS,                          /* back centre */
    ENG_TRUEHD_TFL, ENG_TRUEHD_TFR, ENG_TRUEHD_TSL, ENG_TRUEHD_TSR,
    ENG_TRUEHD_TBL, ENG_TRUEHD_TBR, ENG_TRUEHD_TFC, ENG_TRUEHD_TC,
    ENG_TRUEHD_LW, ENG_TRUEHD_RW,           /* wides */
    ENG_TRUEHD_LFE2,
    ENG_TRUEHD_OBJECT,                      /* a channel of the object presentation */
    ENG_TRUEHD_UNKNOWN
};

typedef struct eng_truehd eng_truehd;

typedef struct {
    int sample_rate;
    int nch;                                /* channels of the presentation decoded */
    int nsamples;                           /* samples per channel this call (0: none yet) */
    const float *pcm[ENG_TRUEHD_MAX_CH];    /* planar, sample / 2^23; owned by the
                                               decoder, valid until its next call */
    int object_presentation;                /* 1: the 16-channel spatial presentation of an
                                               object stream - pcm[] are the OAMD's objects in
                                               its order (its bed objects first) */
    uint8_t label[ENG_TRUEHD_MAX_CH];       /* ENG_TRUEHD_*; ENG_TRUEHD_OBJECT on the object
                                               presentation's channels */
    int noamd;
    struct {
        const uint8_t *data;                /* the object_audio_metadata_payload, byte-aligned
                                               (owned, valid until the next call) */
        int len;                            /* bytes */
        int sample;                         /* where its timing counts from: the sample of this
                                               call's output (0 = pcm[c][0]; may be past
                                               nsamples) - the evo_sample_offset applied */
    } oamd[ENG_TRUEHD_MAX_OAMD];
    int errors;                             /* access units dropped this call (CRC, parity,
                                               parse); their samples are silence */
} eng_truehd_out;

eng_truehd *eng_truehd_create(void);
void eng_truehd_destroy(eng_truehd *t);
/* Forget the stream (a seek): decoding resumes at the next major sync. */
void eng_truehd_reset(eng_truehd *t);

/* Decode one demuxed packet: one or more whole access units (Matroska and
 * M2TS give one each; FFmpeg's raw .thd demuxer may give several). Decodes the
 * highest presentation the stream has - 16 channels for Atmos. Returns the
 * samples per channel written to out (>= 0), or < 0 when nothing could be
 * decoded at all (out->nsamples is 0 then). Before the first major sync,
 * returns 0. */
int eng_truehd_decode(eng_truehd *t, const uint8_t *pkt, int size, eng_truehd_out *out);

#ifdef __cplusplus
}
#endif

#endif
