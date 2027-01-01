/*
 * eng_bt_pcm - PS5VR: the headset's sound to Bluetooth headphones.
 *
 * The ps5vr-ble payload streams to the headphones whatever arrives on its PCM
 * socket (127.0.0.1:9081: s16le, 2 channels, 48 kHz, real time). While the app
 * routes the sound there (eng_bt_pcm_route), the audio output thread hands
 * each rendered stereo slice to eng_bt_pcm_slice() and writes silence to the
 * PS5 port instead - the port must still be written: its blocking paces the
 * audio clock, and lip sync with it. The slice goes into a lock-free single-
 * producer / single-consumer ring (the audio thread never waits on it), and a
 * sender thread drains the ring into the socket, reconnecting with a backoff.
 * While the socket is down the sound stays on the port (eng_bt_pcm_live 0).
 *
 * The ring itself (eng_bt_ring_*) is plain C with no thread or socket in it,
 * for the host tests (app/tests/test_bt_pcm.c).
 */
#ifndef ENG_BT_PCM_H
#define ENG_BT_PCM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ENG_BT_PCM_PORT 9081
/* The line a client sends first; the payload answers "ok\n" (ble/pcm_server.h). */
#define ENG_BT_PCM_HELLO "PS5VRPCM 1"
#define ENG_BT_PCM_RATE 48000

/* -- the ring: interleaved s16 stereo frames, a power of two of them ------- */
typedef struct eng_bt_ring {
    int16_t *buf;                     /* cap * 2 samples */
    uint32_t cap;                     /* frames, a power of two */
    volatile uint32_t w;              /* frames written (the producer's; wraps) */
    volatile uint32_t r;              /* frames read (the consumer's; wraps) */
    volatile uint32_t dropped;        /* frames the producer found no room for */
    volatile uint32_t skipped;        /* frames the consumer jumped over (a backlog) */
} eng_bt_ring;

/* buf holds cap * 2 int16; cap must be a power of two. */
void eng_bt_ring_init(eng_bt_ring *q, int16_t *buf, uint32_t cap);
/* Frames waiting (either side may ask). */
uint32_t eng_bt_ring_fill(const eng_bt_ring *q);
/* The producer: `frames` stereo float frames (NULL: silence), converted to s16
 * (clipped, rounded as the S16 port path). Never waits: what does not fit is
 * dropped - the newest, counted (the consumer owns the read side). Returns the
 * frames stored. */
uint32_t eng_bt_ring_push(eng_bt_ring *q, const float *stereo, uint32_t frames);
/* The consumer: up to `max` frames into out. A backlog over `backlog` frames
 * (the sender stalled) is cut first to the newest `keep` frames, counted in
 * skipped: the headphones then play late audio no longer than that. */
uint32_t eng_bt_ring_pop(eng_bt_ring *q, int16_t *out, uint32_t max, uint32_t backlog, uint32_t keep);
/* The consumer: everything waiting dropped (a new connection starts fresh). */
void eng_bt_ring_flush(eng_bt_ring *q);
/* float -> s16 as the S16 port path: x 32768, rounded, clipped. */
int16_t eng_bt_s16(float v);

/* -- the route (the app's side) ------------------------------------------- */
/* On: the sender thread (started the first time) connects to the payload's
 * PCM socket and the sound goes there while it is connected; off: the socket
 * is closed and the sound stays on the port. */
void eng_bt_pcm_route(int on);
/* 1 while routed and connected: the audio thread gives the slices to the ring
 * and the port silence. */
int eng_bt_pcm_live(void);
/* The headphones' latency, seconds (0 .. 0.5): from a slice handed over here
 * to the earbud (vr_bt_audio follows the payload's latency_ms, smoothed). The
 * audio thread makes the sound leave earlier by what it adds over the port's
 * own lag, only while live - see eng_av_audio_delay_total_s. */
void eng_bt_pcm_set_offset_s(double s);
double eng_bt_pcm_offset_s(void);
/* How much earlier the sound must leave, seconds: while live, that latency
 * less what the port itself takes after a write (port_after_write_s), never
 * below 0; 0 when not live (the port plays it). */
double eng_bt_pcm_lead_s(double port_after_write_s);
/* Sound that leaves through the port to headphones beyond it - HearBridge
 * captures the console's mix there and sends it on: how much later than the
 * port's own it reaches the ears, seconds (0 .. 0.5; 0 none). Unlike ours it
 * comes on top of the port's lag (the port is still in the way), so the sound
 * leaves earlier by all of it - see eng_av_audio_delay_total_s. */
void eng_bt_pcm_set_external_lead_s(double s);
double eng_bt_pcm_external_lead_s(void);

/* -- the audio thread ----------------------------------------------------- */
/* One rendered stereo slice (NULL: a slice of silence). 1: taken for the
 * headphones - give the port silence; 0: not live, the port plays it. */
int eng_bt_pcm_slice(const float *stereo, int frames);

/* Counters for the log and the settings page. */
typedef struct eng_bt_pcm_stats {
    uint64_t sent;                    /* frames written to the socket */
    uint32_t dropped, skipped;        /* ring: no room (newest lost), backlog cut (oldest) */
    uint32_t connects, failures;      /* socket connects made, connect / write failures */
} eng_bt_pcm_stats;
void eng_bt_pcm_get_stats(eng_bt_pcm_stats *out);

/* Tests: another port than 9081 (before the first route). */
void eng_bt_pcm_test_port(int port);
/* The port the payload reports in bt_status ("pcm_port"): 9081, or 9084-9089
 * when another program holds 9081. */
void eng_bt_pcm_set_port(int port);

#ifdef __cplusplus
}
#endif

#endif
