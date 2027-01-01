/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * O relatorio de problema: o que o PS5 junta e o arquivo que o app grava. */
#include "../app_quest/src/diario.c"
#include "../residente/relatorio.h"
#include <sys/stat.h>

int __android_log_write(int p, const char *t, const char *m) { (void)p; (void)t; (void)m; return 0; }
static int s_erros;
#define CHECA(x) do { if (!(x)) { printf("FALHOU linha %d: %s\n", __LINE__, #x); s_erros++; } } while (0)

static void grava(const char *c, const char *ini, size_t meio, const char *fim)
{
    FILE *f = fopen(c, "wb");
    fputs(ini, f);
    for (size_t i = 0; i < meio; i++) fputc('.', f);
    fputs(fim, f);
    fclose(f);
}
int main(void)
{
    const char *p = "../build/testes/rel";
    mkdir(p, 0755);
    remove("../build/testes/rel/captura.log");
    grava("../build/testes/rel/residente.log", "COMECO 192.168.1.3\n", 5u << 20, "\nQUEDA: ip 10.0.0.7 fw 13.60\n");
    grava("../build/testes/rel/residente_anterior.log", "curto\n", 0, "ANTES");
    uint32_t n = 0;
    char *r = rel_juntar(p, &n);
    CHECA(r && n > 200u << 10 && n < 500u << 10);
    const char *arq = "../build/testes/rel/saida.txt";
    diario_anexar((const uint8_t *)"cedo", 4);          /* sem relatorio pedido: nada */
    diario(4, "log do Quest 192.168.1.4");
    CHECA(diario_gravar(arq, "cabecalho\n") == 0);
    diario_anexar((const uint8_t *)r, n);
    diario_anexar((const uint8_t *)"SOBRA", 5);         /* so uma vez */
    free(r);
    static char t[1 << 20];
    FILE *f = fopen(arq, "rb");
    t[fread(t, 1, sizeof t - 1, f)] = 0;
    fclose(f);
    CHECA(!strncmp(t, "cabecalho\n", 10) && strstr(t, "log do Quest x.x.x.x") && strstr(t, "COMECO x.x.x.x"));
    CHECA(strstr(t, "QUEDA: ip x.x.x.x fw 13.60") && strstr(t, "ANTES") && strstr(t, "[...]"));
    CHECA(!strstr(t, "192.168") && !strstr(t, "10.0.0.7") && !strstr(t, "SOBRA") && !strstr(t, "captura.log"));
    printf("%s: relatorio com o registro do PS5\n", s_erros ? "FALHOU" : "OK");
    return s_erros != 0;
}
