#ifndef ENG_THREAD_H
#define ENG_THREAD_H

#include <pthread.h>

/*
 * Playback threads run FFmpeg and the console's decoder libraries, and the
 * console's default pthread stack is too small for them: an ordinary H.264
 * stream overflowed it inside sceVideodec2Decode (SIGSEGV on the guard page
 * of the video decode thread). Every thread that decodes, demuxes or opens a
 * stream is created through this instead, with an explicit stack.
 */
#define ENG_THREAD_STACK_BYTES (1u << 20)

static inline int eng_thread_create(pthread_t *thread, void *(*fn)(void *), void *arg)
{
    pthread_attr_t attr;
    int rc;

    if (pthread_attr_init(&attr) != 0)
        return pthread_create(thread, NULL, fn, arg);
    pthread_attr_setstacksize(&attr, ENG_THREAD_STACK_BYTES);
    rc = pthread_create(thread, &attr, fn, arg);
    pthread_attr_destroy(&attr);
    return rc;
}

#ifdef __cplusplus
extern "C" {
#endif
/* What this thread is, for FFmpeg's log lines ("[poster] IO error: ..."):
 * NULL for none. Defined (weak) by the files whose threads set it. */
extern __thread const char *eng_log_tag;
/*
 * Threads FFmpeg starts with no attributes get the console's default stack,
 * which its H.264 frame workers overflow. Between begin and end, a thread the
 * CALLING thread starts that way gets an ENG_THREAD_STACK_BYTES stack of its
 * own (with a guard page), unmapped when it is joined - see eng_thread.c.
 * Bracket the call that starts them (avcodec_open2).
 */
void eng_thread_big_stacks_begin(void);
void eng_thread_big_stacks_end(void);
#ifdef __cplusplus
}
#endif

#endif
