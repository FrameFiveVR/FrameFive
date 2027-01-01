/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * O log do app: /data/fantasma/log.txt (o anterior vira log_anterior.txt) e o
 * log do sistema. Uma linha por vez, gravada na hora: o app escreve pouco. */
#include "eng_boot_log.h"
#include "fantasma.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

int sceKernelDebugOutText(int channel, const char *text);
uint64_t sceKernelGetProcessTime(void);

#define DIR_LOG "/data/fantasma"
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static FILE *s_fp;
static char s_early[16384];          /* linhas de antes de o arquivo abrir */
static size_t s_early_n;

static void open_file(void)          /* com s_lock */
{
    static int tries;
    if (s_fp || tries >= 50)
        return;
    tries++;
    mkdir(DIR_LOG, 0777);
    rename(DIR_LOG "/log.txt", DIR_LOG "/log_anterior.txt");
    s_fp = fopen(DIR_LOG "/log.txt", "w");
    if (s_fp && s_early_n) {
        fwrite(s_early, 1, s_early_n, s_fp);
        fflush(s_fp);
    }
}

static void put(const char *fmt, va_list ap)
{
    char msg[700], line[760];
    vsnprintf(msg, sizeof msg, fmt, ap);
    const uint64_t us = sceKernelGetProcessTime();
    int n = snprintf(line, sizeof line, "[%6llu.%03llu] %s\n", (unsigned long long)(us / 1000000),
                     (unsigned long long)(us / 1000 % 1000), msg);
    if (n < 0)
        return;
    pthread_mutex_lock(&s_lock);
    if (s_fp) {
        fwrite(line, 1, (size_t)n, s_fp);
        fflush(s_fp);
    } else if (s_early_n + (size_t)n <= sizeof s_early) {
        memcpy(s_early + s_early_n, line, (size_t)n);
        s_early_n += (size_t)n;
    }
    pthread_mutex_unlock(&s_lock);
    char k[780];
    snprintf(k, sizeof k, "FANTASMA %s", line);
    sceKernelDebugOutText(0, k);
}

void eng_boot_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); put(fmt, ap); va_end(ap); }
void fan_host_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); put(fmt, ap); va_end(ap); }
void eng_boot_log_flush(void)
{
    pthread_mutex_lock(&s_lock);
    open_file();
    pthread_mutex_unlock(&s_lock);
}
int fan_log_aberto(void) { return s_fp != NULL; }
uint64_t fan_host_now_us(void) { return sceKernelGetProcessTime(); }
