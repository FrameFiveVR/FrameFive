/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * A regra da batida (esp_batida) com um jogo de uma ou duas linhas recebendo o aviso, em ordem sorteada.
 * antiga = so a ultima que acordou conta; nova = avisos.h. */
#include <stdio.h>
#include <stdlib.h>
#include "../modulo/avisos.h"
static void rodar(int nova, int linhas, int *entregues, int *seguradas, int *perdidas)
{
    avisos_t a = {{0}, 0};
    uintptr_t ultima = 0;
    unsigned pedidos = 1, mostrada = 0, vista = 0, usa = 0, lida_jogo = 0;
    *entregues = *seguradas = *perdidas = 0;
    srand(7);
    for (int b = 0; b < 900; b++) {
        if (pedidos != mostrada) {
            if (!usa || vista == mostrada) { mostrada++; ++*entregues; } else ++*seguradas;
        }
        /* a linha 1 recebe e le; a 2 so recebe. Metade das vezes a 2 acorda entre as duas coisas */
        const int no_meio = linhas == 2 && rand() % 2;
        if (linhas == 2 && !no_meio) { ultima = 2; avisos_recebeu(&a, 2); }
        ultima = 1; avisos_recebeu(&a, 1);
        if (no_meio) { ultima = 2; avisos_recebeu(&a, 2); }
        if (nova ? avisos_atende(&a, 1) : ultima == 1) { usa = 1; vista = mostrada; }
        if (mostrada - lida_jogo > 1) ++*perdidas;
        lida_jogo = mostrada;
        if (pedidos == mostrada) pedidos++;      /* o jogo entrega o seguinte quando ve o anterior na tela */
        /* uma linha que nao recebe avisos tambem pergunta o estado: nunca pode contar */
        if (nova && avisos_atende(&a, 99)) { puts("ERRADO: linha de fora contou"); exit(1); }
    }
}
int main(void)
{
    int e, s, p, ruim = 0;
    for (int nova = 0; nova < 2; nova++)
        for (int l = 1; l <= 2; l++) {
            rodar(nova, l, &e, &s, &p);
            printf("regra %s, %d linha(s): %d quadros e %d seguradas em 900 batidas, %d trocas perdidas\n", nova ? "nova  " : "antiga", l, e, s, p);
            if (nova && (e < 899 || s || p)) ruim = 1;
            if (!nova && l == 2 && s < 200) ruim = 1;   /* o defeito tem que aparecer na regra antiga */
        }
    avisos_t a = {{0}, 0};
    for (uintptr_t i = 1; i <= 20; i++) avisos_recebeu(&a, i);
    if (!avisos_atende(&a, 20) || avisos_atende(&a, 1)) ruim = 1;
    puts(ruim ? "ERRADO: avisos" : "OK: avisos");
    return ruim;
}
