/*
 * eng_bdiso - PS5VR: a Blu-ray disc image (.iso) played as one MPEG-TS stream.
 *
 * The image's main title (its longest playlist, counting a clip played over
 * and over once), or the one asked for, is
 * read clip after clip from inside the image (eng_udf.c) and handed to FFmpeg
 * through an AVIOContext, as one stream of 192-byte packets - the left eye's
 * .m2ts, or for a 3D title each clip's .ssif with both eyes, joined by
 * eng_mvc_join.c as from a folder. Where a playlist's clips do not run on in
 * time, their timestamps are moved so the stream does. Decrypted images only:
 * an AACS-encrypted one is refused.
 *
 * Used by one thread at a time; nothing here is thread-safe.
 */
#ifndef ENG_BDISO_H
#define ENG_BDISO_H

#include <stddef.h>
#include <stdint.h>

#include "eng_udf.h"

#ifdef __cplusplus
extern "C" {
#endif

struct AVIOContext;
struct AVFormatContext;

#define ENG_BDISO_ERR       (-1)
#define ENG_BDISO_ENCRYPTED (-2)   /* AACS: the streams are encrypted */

typedef struct eng_bdiso eng_bdiso;

typedef struct {
    int    playlist;               /* the .mpls played (00800.mpls: 800) */
    double seconds;                /* its length */
    int    clips;
    int    stereo;                 /* 3D: each clip's .ssif is read */
    int    base_view_right;        /* 3D: the MVC base view is the right eye */
    int    chapters;               /* its entry marks (eng_bdiso_chapters) */
    char   volume[128];
} eng_bdiso_info;

/* A title to choose (eng_bdiso_titles). */
typedef struct {
    int    playlist;               /* open "<image>#playlist=N" to play it */
    double seconds;
    int    clips;
    int    stereo;                 /* plays in 3D */
    int    chapters;
} eng_bdiso_title;

/* 1 for a path naming a disc image: ".iso", maybe with "#playlist=N" after it. */
int eng_bdiso_is_image(const char *path);
/* The N of a "#playlist=N" after the image's name, or -1. */
int eng_bdiso_playlist_of(const char *path);

/* A 3D folder rip's clip (.../BDMV/STREAM/x.m2ts): 1 when the playlist that
 * plays it says its MVC base view is the right eye (as base_view_right). */
int eng_bdiso_folder_base_view_right(const char *m2ts);

/* The image read through read(opaque, ...); playlist -1 for the main title.
 * 0 and *out, or ENG_BDISO_ERR / ENG_BDISO_ENCRYPTED with err saying why. */
int eng_bdiso_open(eng_udf_read_fn read, void *opaque, int playlist, eng_bdiso **out,
                   char *err, size_t err_size);
const eng_bdiso_info *eng_bdiso_get_info(const eng_bdiso *b);

/* The image's titles to choose from, without its menus: up to max into out,
 * the most different picture first (a clip played over and over counts
 * once, so a menu loop is not taken for the film) - the first is the main
 * title, what playlist -1 opens - then every other playable one with a
 * minute or more of its own picture, one of each run of clips (a
 * disc lists a title many times over: for its languages, or to hide it). The
 * count, or ENG_BDISO_ERR / ENG_BDISO_ENCRYPTED with err. volume: the disc's
 * name. */
int eng_bdiso_titles(eng_udf_read_fn read, void *opaque, eng_bdiso_title *out, int max,
                     char *volume, size_t volume_size, char *err, size_t err_size);

/* The title's chapters, its playlist's entry marks: their count, and in
 * *starts (b's own) where each begins, in seconds from the title's start. */
int eng_bdiso_chapters(const eng_bdiso *b, const double **starts);
/* The chapters as fmt's AVChapters (after avformat_open_input; none if it
 * has some already), on the stream's timestamps: 90 kHz, the title starting
 * at its first play item's in time. 0, or a negative AVERROR. */
int eng_bdiso_add_chapters(const eng_bdiso *b, struct AVFormatContext *fmt);
/* The title's audio and subtitle streams' languages, from its playlist's
 * stream table (a disc's clips seldom tag them), set on fmt's streams that
 * have none (or only a placeholder: "und", qaa-qtz), by PID - after
 * avformat_find_stream_info: MPEG-TS makes its streams while probing
 * (eng_stream_io_after_probe). The count tagged. */
int eng_bdiso_add_languages(const eng_bdiso *b, struct AVFormatContext *fmt);
/* The title's bytes for FFmpeg's mpegts demuxer (freed by eng_bdiso_close). */
struct AVIOContext *eng_bdiso_avio(eng_bdiso *b);
/* Reads the title's stream at off (what the AVIOContext gives): bytes read,
 * 0 at its end, negative on error. */
int eng_bdiso_read(eng_bdiso *b, uint8_t *buf, int len, int64_t off);
int64_t eng_bdiso_size(const eng_bdiso *b);
/* After avformat_close_input(). */
void eng_bdiso_close(eng_bdiso *b);

#ifdef __cplusplus
}
#endif

#endif
