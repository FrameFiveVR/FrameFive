/* SPDX-License-Identifier: GPL-3.0-or-later
 * FrameFive: the sound part's server must open its door again after the listening socket dies (rest mode). */
#include "../captura/gv_capture_server.c"
#include <fcntl.h>
#include <pthread.h>
uint32_t fan_captura_quest(void) { return 0; }
static int stop;
static void *serve(void *x) { (void)x; gv_capture_opts o = {.port = 39768, .idle_exit_s = 100, .log_path = "/dev/stdout", .stop = &stop}; gv_capture_serve(&o); return NULL; }
static int liga(void) { int s = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(39768), .sin_addr.s_addr = htonl(0x7f000001)}; int r = connect(s, (void *)&a, sizeof a); close(s); return r == 0; }
int main(void)
{
    pthread_t t; pthread_create(&t, NULL, serve, NULL); usleep(300000);
    int ok = liga();
    for (int k = 0; k < 2; k++) {
        usleep(300000);
        for (int f = 3; f < 64; f++) { int v = 0; socklen_t n = sizeof v; if (!getsockopt(f, SOL_SOCKET, SO_ACCEPTCONN, &v, &n) && v) { if (k) { int d = open("/dev/null", O_RDONLY); dup2(d, f); close(d); } else shutdown(f, SHUT_RDWR); } }
        usleep(1800000);
        const int de = liga(); printf("%s: door open again (%s)\n", de ? "certo" : "ERRADO", k ? "socket gone" : "socket shut"); ok &= de;
    }
    stop = 1; pthread_join(t, NULL);
    return !ok;
}
