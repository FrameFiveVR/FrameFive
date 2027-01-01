/*
 * eng_demux.h — the demux thread: one av_read_frame loop feeding the video /
 * audio packet queues, plus the in-place (no-reopen) seek path it services.
 *
 * Verbatim move of the PROSPERO_TRUE_AV_SEEK region + the two PacketQueue
 * instances + the stream indices from main.c — Track A step A5 of
 * docs/modularisation-plan.md.
 *
 * TRANSITIONAL: still reads the playback-core decode context (play_fmt /
 * play_ctx / play_frame / play_pkt), the video-decode flags and g_pp_pb from
 * main.c as plain externs. The seek executor's codec-flush / clock-reset guts
 * move into the playback session at A7; the pp_playback notify calls become a
 * passed-in pointer.
 */
#ifndef ENG_DEMUX_H
#define ENG_DEMUX_H

#include <pthread.h>

#include "eng_packet_queue.h"

/* Buffered media time, not a fixed wall-clock delay. Network startup and
 * seeks have distinct cushions; failures remain bounded without early play. */
#define ENG_PREBUFFER_STARTUP_US (15LL * 1000000)
#define ENG_PREBUFFER_SEEK_US (5LL * 1000000)
#define ENG_PREBUFFER_STARTUP_MAX_MS 60000
#define ENG_PREBUFFER_SEEK_MAX_MS 30000

#ifdef __cplusplus
extern "C" {
#endif

/* The demux thread's output queues. Cleared by start/stop_video_playback and
 * drained by the video-decode thread, all still in main.c. */
extern PacketQueue video_packet_queue;
extern PacketQueue audio_packet_queue;

/* Selected stream indices — written by start_video_playback's stream select. */
extern int video_stream_index;
extern int audio_stream_index;

/* Demux thread handle + run flag (spawned / joined by main.c). */
extern volatile int demux_thread_running;
extern pthread_t    demux_thread;

void *demux_thread_func(void *arg);

/* Queue an in-place seek to `target_seconds`; the demux thread performs it on
 * its next loop. `restore_paused` = leave playback paused afterwards.
 * Returns 0 when no file is open. */
int prospero_request_inplace_seek(double target_seconds, int restore_paused);
/* the position a seek starts from, set before it is requested (see eng_demux.c) */
extern double prospero_seek_from_seconds;
/* where the clocks last started from - the open's start or resume point, the
 * last seek that landed - as a position: a failed seek goes back from it */
extern double eng_demux_landed_seconds;

/* Where the playing stream's timestamps begin, in seconds (0 when unknown).
 * A position (what the UI shows, from 0) is this much earlier than the
 * stream's own time: a Blu-ray title's begins at its first play item's in
 * time - 600 s on most discs - an MPEG-TS's at a second or more, an MKV's
 * at 0. Seeks are made in the stream's time. */
double eng_demux_start_seconds(void);

/* A seek is queued, running, or only just finished. */
int eng_demux_seek_busy(void);
/* Milliseconds since the last seek finished (a large number before any). */
long long eng_demux_ms_since_seek(void);
/* When the last seek finished (0 before any): which seek it was. */
long long eng_demux_seek_done_ms(void);
/* A seek is queued or running (not the 1.5 s after it, as seek_busy). */
int eng_demux_seek_running(void);

/* Prepare this session's initial network hold before creating any workers.
 * Local files stay unheld, and no timeout state leaks from a previous file. */
void eng_demux_prebuffer_open(int network);

/* Re-arm the pre-buffer mid-play (an underrun): decoders and clocks hold until
 * `target_us` of video is queued or `max_ms` passes. */
void eng_demux_rebuffer(int64_t target_us, int max_ms);

/* 0..1 toward the current pre-buffer target. */
float eng_demux_prebuffer_progress(void);

/* A strict startup/seek refill expired below its target and queue budgets.
 * The player must report failure, not release a nearly empty queue. */
int eng_demux_prebuffer_timed_out(void);

/* Seconds of playback queued ahead of the decoder. */
double eng_demux_buffered_s(void);

#ifdef __cplusplus
}
#endif

#endif /* ENG_DEMUX_H */
