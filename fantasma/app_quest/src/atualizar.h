/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * Achar o PS5 na rede, ligar o NexoVR nele e trazer versoes novas, tudo sem PC. */
#pragma once
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#define PORTA_CARREGADOR 9021      /* a porta que recebe programas num PS5 desbloqueado */
#define DESCANSO_MS 60000          /* depois de fechar um jogo, o console precisa deste tempo antes de receber o programa */

typedef struct {
    _Atomic uint32_t ps5;          /* o PS5 que respondeu na porta do carregador (0 = nenhum) */
    _Atomic int procura;           /* o menu quer que procure */
    _Atomic int ip_digitado;       /* 0 nada, 1 conferindo, 2 respondeu, 3 nao respondeu */
    _Atomic int envio;             /* 0 nada, 1 enviando, 2 enviado, 3 nao deu */
    _Atomic int baixa;             /* -1 parado; 0..100 baixando; 200 confirmar; 300 nao deu; 301 desistiu */
    _Atomic int conferiu;          /* 1 = ja se sabe qual e a ultima versao */
    char nova[16];                 /* a ultima versao publicada; vale depois de conferiu */
} atualizar_t;
extern atualizar_t g_atu;

void atu_iniciar(void *atividade);          /* ANativeActivity */
void atu_enviar(void);                      /* manda o programa que vem dentro do app ao g_atu.ps5 */
int atu_ip(const char *texto);              /* endereco digitado: 0 = vai conferir, -1 = nao e da rede de casa */
void atu_baixar(void);                      /* baixa e instala g_atu.nova */
void atu_java_relato(const char *url, const char *arquivo, char *codigo, size_t n);   /* de qualquer linha; codigo vazio = nao deu */
int atu_continuar(void);                    /* 1 = acabou de atualizar o app a pedido da pessoa: falta o PS5 */

/* -- contas sem nada do Android, para o teste no PC -- */
static inline int atu_versao(const char *v)   /* "1.0.2" -> numero que cresce; -1 = nao e versao */
{
    int n[3] = {0}, k = 0, tem = 0;
    for (; *v; v++) {
        if (*v >= '0' && *v <= '9') { n[k] = n[k] * 10 + (*v - '0'); tem = 1; if (n[k] > 999) return -1; }
        else if (*v == '.' && tem && k < 2) { k++; tem = 0; }
        else return -1;
    }
    return k == 2 && tem ? n[0] * 1000000 + n[1] * 1000 + n[2] : -1;
}
static inline int atu_mais_nova(const char *a, const char *b)   /* a > b, e as duas sao versoes */
{
    const int x = atu_versao(a), y = atu_versao(b);
    return x >= 0 && y >= 0 && x > y;
}
/* so redes de casa: nada sai para a internet. ip na ordem da maquina */
static inline int atu_de_casa(uint32_t ip)
{
    return ip >> 24 == 10 || ip >> 20 == 0xac1 || ip >> 16 == 0xc0a8;
}
/* Quanto falta para poder enviar. limpo_ms: desde quando se sabe que nao ha jogo aberto (0 = ha, ou nao se sabe) */
static inline int atu_falta_ms(double agora, double limpo_ms)
{
    if (limpo_ms <= 0) return DESCANSO_MS;
    const double f = DESCANSO_MS - (agora - limpo_ms);
    return f > 0 ? (int)f : 0;
}
