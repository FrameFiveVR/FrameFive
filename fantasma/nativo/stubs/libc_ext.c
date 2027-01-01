/*
 * the engine - Phase 1b task 4: small libc gap fillers for the app module.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The static SDK libc.a (linked last, for __emutls_get_address) already carries
 * real C-locale implementations of the xlocale `*_l` family (no-locale.o),
 * gmtime_r/localtime_r, nl_langinfo, __assert, posix_fadvise, etc. This file
 * only covers what libc.a still can't give us cleanly:
 *
 *   _setjmp / _longjmp   - not in this libc.a; alias to the plain forms
 *                          (which the console libc exports).
 *   dladdr               - pulling libc.a's dladdr.o drags in the private
 *                          rtld interface (__dlopen ...) that no SDK stub
 *                          resolves; a local no-op def keeps that object out.
 *   __dl* internals      - belt-and-braces stubs in case something else pulls
 *                          the rtld path; harmless if unreferenced.
 *   recvmmsg / sendmmsg  - absent everywhere; the engine's networking is TCP, and the
 *                          UDP callers all fall back per-message.
 *   fcntl, socket        - what the console refuses an app: O_NONBLOCK on a
 *                          socket, and SOCK_NONBLOCK when it is made (SO_NBIO
 *                          does it), close-on-exec.
 *   ZSTD_trace_*         - zstd's optional tracing hooks (weak: no tracer), which
 *                          the app's imports would otherwise have to name.
 *   getaddrinfo / etc    - now in eng_dns.c (#91): the console's own resolver,
 *                          not a hand-rolled DNS client.
 *
 * Compiled INTO eboot.bin as local defs (never imports, never NULL).
 */

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <unistd.h>
#include <time.h>
#include <pthread.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/time.h>
#include <fcntl.h>
#include <stdarg.h>

#ifndef INADDR_ANY
#define INADDR_ANY ((uint32_t)0x00000000)
#endif
#ifndef INADDR_LOOPBACK
#define INADDR_LOOPBACK ((uint32_t)0x7f000001)
#endif

/* ------------------------------------------------------------------ setjmp -- */
/* _setjmp/_longjmp differ from setjmp/longjmp only by not touching the signal
 * mask. Tail-jump to the plain forms. */
__asm__(
    ".globl _setjmp\n"
    "_setjmp:\n"
    "    jmp *setjmp@GOTPCREL(%rip)\n"
    ".globl _longjmp\n"
    "_longjmp:\n"
    "    jmp *longjmp@GOTPCREL(%rip)\n"
);

/* --------------------------------------------------------------- dl* / dladdr */
int dladdr(const void *addr, void *info)
{
    (void)addr; (void)info;
    return 0;   /* "not found" - callers use it only for backtrace symbols */
}

void *__dlopen(const char *path, int mode) { (void)path; (void)mode; return NULL; }
void *__dlsym(void *h, const char *sym)    { (void)h; (void)sym; return NULL; }
int   __dlclose(void *h)                   { (void)h; return -1; }
char *__dlerror(void)                      { return (char *)"unsupported"; }

/* ------------------------------------------------------------------- fcntl -- */
/* In an app (not in a payload), fcntl(F_SETFL, O_NONBLOCK) and ioctl(FIONBIO)
 * on a socket fail with EACCES and leave it blocking, measured on 12.40 in
 * 2026-11. FFmpeg and libsmb2 ignore that and connect(), which then blocks for
 * the kernel's 75 s toward a host that is off - past Back and every open
 * deadline. Sony's own socket option sets it. F_SETFD (close-on-exec) fails
 * with EINVAL as well, and an app never execs: done. Anything else is the
 * console's fcntl, its result and errno as they were. */
#define PS5_SO_NBIO 0x1200
extern int _fcntl(int fd, int cmd, ...);          /* libkernel's fcntl, by its other name */

int fcntl(int fd, int cmd, ...)
{
    va_list ap;
    va_start(ap, cmd);
    const intptr_t arg = va_arg(ap, intptr_t);    /* (an int or a pointer, by cmd) */
    va_end(ap);
    const int r = _fcntl(fd, cmd, arg);
    if (cmd == F_SETFD && r == -1 && errno == EINVAL)
        return 0;
    if (cmd == F_SETFL) {
        /* a socket's SO_NBIO follows O_NONBLOCK both ways, whether or not the
         * console took the flag (anything else: setsockopt fails, harmless) */
        const int saved = errno;
        const int nbio = (arg & O_NONBLOCK) != 0;
        const int set = setsockopt(fd, SOL_SOCKET, PS5_SO_NBIO, &nbio, sizeof nbio) == 0;
        errno = saved;
        if (r == -1 && set)
            return 0;                             /* a socket: done */
    }
    return r;
}

/* SOCK_NONBLOCK asked for as a socket is made (curl does) is ignored the same
 * way: the socket stays blocking, and curl's TLS reads wait for bytes that
 * never come (FTPS on 12.40, 2026-11). Linked with --wrap=socket (build.sh):
 * every socket() lands here, and gets SO_NBIO instead. */
#ifndef SOCK_NONBLOCK
#define SOCK_NONBLOCK 0x20000000                  /* (FreeBSD's: hidden by _POSIX_C_SOURCE) */
#endif
int __real_socket(int domain, int type, int protocol);

int __wrap_socket(int domain, int type, int protocol)
{
    const int nonblock = (type & SOCK_NONBLOCK) != 0;
    const int fd = __real_socket(domain, type & ~SOCK_NONBLOCK, protocol);
    if (fd >= 0 && nonblock) {
        const int on = 1;
        if (setsockopt(fd, SOL_SOCKET, PS5_SO_NBIO, &on, sizeof on) != 0)
            _fcntl(fd, F_SETFL, _fcntl(fd, F_GETFL, 0) | O_NONBLOCK);   /* (one SO_NBIO doesn't take) */
    }
    return fd;
}

/* ------------------------------------------------------------- zstd hooks -- */
/* libzstd (curl's zstd-encoded downloads) calls these when a tracer defines
 * them; none here: 0 is "not traced". */
unsigned long long ZSTD_trace_decompress_begin(const void *dctx)
{
    (void)dctx;
    return 0;
}
void ZSTD_trace_decompress_end(unsigned long long ctx, const void *trace)
{
    (void)ctx;
    (void)trace;
}

/* ------------------------------------------------------------ batch sockets -- */
int recvmmsg(int s, void *msgvec, unsigned int vlen, int flags, const void *timeout)
{
    (void)s; (void)msgvec; (void)vlen; (void)flags; (void)timeout;
    errno = ENOSYS;
    return -1;
}
int sendmmsg(int s, void *msgvec, unsigned int vlen, int flags)
{
    (void)s; (void)msgvec; (void)vlen; (void)flags;
    errno = ENOSYS;
    return -1;
}
