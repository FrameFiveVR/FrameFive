/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * Os consertos que vieram dos relatos: a lista de jogos em mais de uma pasta, o cabo que cai sem parar e o relatorio que
 * leva o comeco do ultimo jogo. */
#define FICHAS_RAIZ "../build/testes/raiz"
#include "../residente/fichas.h"
#include "../residente/cabo_pausa.h"
#include "../residente/relatorio.h"
#include <sys/stat.h>

static int s_erros;
#define CHECA(x) do { if (!(x)) { printf("FALHOU linha %d: %s\n", __LINE__, #x); s_erros++; } } while (0)
static void pasta(const char *c)
{
    char b[256];
    snprintf(b, sizeof b, FICHAS_RAIZ "%s", c);
    for (char *p = b + strlen(FICHAS_RAIZ); *p; p++)
        if (*p == '/') { *p = 0; mkdir(b, 0755); *p = '/'; }
    mkdir(b, 0755);
}
static int tem(char ids[][10], int n, const char *id) { int k = 0; for (int i = 0; i < n; i++) k += !strcmp(ids[i], id); return k; }

int main(void)
{
    char ids[FICHAS_MAX][10];
    static char um[1][10];
    CHECA(fichas_listar(ids, FICHAS_MAX) == -1);
    pasta("/system_data/priv/appmeta/CUSA05312");        /* so aqui: era o jogo que sumia da lista */
    CHECA(fichas_listar(ids, FICHAS_MAX) == 1 && tem(ids, 1, "CUSA05312") == 1);
    pasta("/user/appmeta/PPSA15035"); pasta("/user/appmeta/external/CUSA09274"); pasta("/system_data/priv/appmeta/PPSA15035");
    pasta("/user/appmeta/NPXS40000"); pasta("/user/appmeta/CUSA0927");
    const int n = fichas_listar(ids, FICHAS_MAX);
    CHECA(n == 3 && tem(ids, n, "PPSA15035") == 1 && tem(ids, n, "CUSA09274") == 1 && tem(ids, n, "CUSA05312") == 1);
    CHECA(fichas_listar(um, 1) == 1);

    cabo_pausa p = {0};
    CHECA(pausa_caiu(&p, 1000, 900) == 0 && pausa_caiu(&p, 9000, 4000) == 0 && pausa_caiu(&p, 15000, 3000) == 60000);
    CHECA(pausa_caiu(&p, 80000, 900) == 0 && pausa_caiu(&p, 84000, 900) == 0 && pausa_caiu(&p, 88000, 900) == 120000);
    for (int i = 0; i < 9; i++) CHECA(pausa_caiu(&p, 300000 + (uint64_t)i * 4000, 900) <= 240000);
    CHECA(pausa_caiu(&p, 900000, 600000) == 0 && p.n == 1 && !p.espera);          /* ficou firme: esquece */
    p = (cabo_pausa){0};
    for (int i = 0; i < 20; i++) CHECA(pausa_caiu(&p, (uint64_t)i * 40000, 38000) == 0);   /* queda de vez em quando: nunca pausa */

    const char *r = "../build/testes/rel2";
    mkdir(r, 0755);
    FILE *f = fopen("../build/testes/rel2/residente.log", "wb");
    fputs("[1.000] ligado\n", f);
    for (int i = 0; i < 9000; i++) fputs("rastro do primeiro jogo ...........\n", f);
    fputs("[50.000] abriu PPSA11111, pid 9\n", f);
    for (int i = 0; i < 9000; i++) fputs("rastro do segundo jogo ............\n", f);
    fputs("[90.000] abriu PPSA13640, pid 10\nsom: PortCreate do ultimo\n", f);
    for (int i = 0; i < 9000; i++) fputs("rastro do ultimo jogo .............\n", f);
    fputs("FIM\n", f);
    fclose(f);
    uint32_t q = 0;
    char *b = rel_juntar(r, &q);
    b[q] = 0;
    CHECA(strstr(b, "abriu PPSA13640") && strstr(b, "PortCreate do ultimo") && !strstr(b, "abriu PPSA11111") && strstr(b, "FIM"));
    CHECA(q < 270u << 10);
    free(b);
    printf("%s: lista de jogos, cabo caindo e relatorio do ultimo jogo\n", s_erros ? "FALHOU" : "OK");
    return s_erros != 0;
}
