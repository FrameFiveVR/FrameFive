/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * nexovr-capture.elf, um payload: grava a TV com o codificador do PS5 e manda
 * ao PC anotado em /data/nexovr/pc.txt. Sai sozinho depois de 10 minutos sem
 * ninguem. Nao mexe em jogo nem em arquivo alheio. Log: /data/nexovr/captura.log. */
#include "gv_capture_server.h"

#include <arpa/inet.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

extern uint32_t fan_captura_pc;

/* o Quest de agora: o residente anota em quest.txt o que achou na rede; pc.txt e o escrito a mao */
uint32_t fan_captura_quest(void)
{
    static const char *const onde[] = {"/data/nexovr/quest.txt", "/data/nexovr/pc.txt"};
    for (int i = 0; i < 2; i++) {
        char t[64] = {0};
        struct in_addr a;
        FILE *f = fopen(onde[i], "r");
        if (!f)
            continue;
        if (!fgets(t, sizeof t, f))
            t[0] = 0;
        fclose(f);
        t[strcspn(t, " \r\n")] = 0;
        if (inet_pton(AF_INET, t, &a) == 1 && a.s_addr)
            return a.s_addr;
    }
    return 0;
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    fan_captura_pc = fan_captura_quest();
    gv_capture_opts o = {.port = 9768, .idle_exit_s = 4 * 3600, .log_path = "/data/nexovr/captura.log", .stop = 0};
    return gv_capture_serve(&o);
}
