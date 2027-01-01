/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * Onde o PS5 guarda a ficha (nome, capa) de cada jogo instalado. Um jogo pode estar so numa destas pastas. */
#pragma once
#include <dirent.h>
#include <stdio.h>
#include <string.h>

#ifndef FICHAS_RAIZ
#define FICHAS_RAIZ ""
#endif
static const char *const k_fichas[] = {FICHAS_RAIZ "/user/appmeta", FICHAS_RAIZ "/user/appmeta/external",
                                       FICHAS_RAIZ "/system_data/priv/appmeta"};
#define FICHAS_N ((int)(sizeof k_fichas / sizeof k_fichas[0]))
#define FICHAS_MAX 512

/* Junta os jogos (PPSA/CUSA + 5 letras) de todas as pastas, sem repetir. Devolve quantos; -1 = nenhuma pasta abriu. */
static int fichas_listar(char ids[][10], int max)
{
    int n = 0, abriu = 0;
    for (int p = 0; p < FICHAS_N; p++) {
        DIR *d = opendir(k_fichas[p]);
        if (!d) continue;
        abriu = 1;
        for (struct dirent *e; n < max && (e = readdir(d));) {
            if ((strncmp(e->d_name, "CUSA", 4) && strncmp(e->d_name, "PPSA", 4)) || strlen(e->d_name) != 9) continue;
            int i = 0;
            while (i < n && strcmp(ids[i], e->d_name)) i++;
            if (i == n) memcpy(ids[n++], e->d_name, 10);
        }
        closedir(d);
    }
    return abriu ? n : -1;
}
