/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * O envio do relato, em outra linha para o menu nao parar. */
#include "nexo.h"
#include "atualizar.h"
#include "relatar.h"

#include <stdio.h>
#include <unistd.h>

relato_t g_relato;
static char s_arq[480];

static void *mandar(void *x)
{
    (void)x;
    for (int i = 0; i < 80 && !diario_inteiro(); i++) usleep(100000);
    if (!diario_inteiro()) {
        static const char sem[] = "\n===== the PS5 log did not arrive =====\n";
        diario_anexar((const uint8_t *)sem, sizeof sem - 1);
    }
    char cod[8] = "";
    if (RELATO_URL[0]) atu_java_relato(RELATO_URL, s_arq, cod, sizeof cod);
    memcpy(g_relato.codigo, cod, sizeof cod);
    LOGI("relato: %s", cod[0] ? "enviado" : "nao deu para enviar; ficou guardado no Quest");
    atomic_store(&g_relato.estado, cod[0] ? 2 : 3);
    return NULL;
}

void relato_enviar(const char *arquivo)
{
    int e = atomic_load(&g_relato.estado);
    if (e == 1 || !atomic_compare_exchange_strong(&g_relato.estado, &e, 1)) return;
    snprintf(s_arq, sizeof s_arq, "%s", arquivo);
    pthread_t t;
    if (pthread_create(&t, NULL, mandar, NULL) == 0) pthread_detach(t);
    else atomic_store(&g_relato.estado, 3);
}
