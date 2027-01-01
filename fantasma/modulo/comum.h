/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * O acordo entre o modulo (dentro do jogo) e o residente (fora dele). Os dois
 * sao de 64 bits; os ponteiros sao enderecos do jogo. Ideia do Ghost VR (agent.h). */
#pragma once
#include <stdint.h>

#define MOD_MAGICA   0x31304d41464e4146ull   /* "FANFAM01" */
#define MOD_LOG      (64 * 1024)
#define MOD_OP_SEM_HEADSET 1u                /* diz que nao ha headset */
#define MOD_OP_MEMORIA_ANTES 2u             /* reserva a memoria da TV ja na entrada */
#define MOD_OP_SO_OLHAR 4u                  /* o residente nao entra: so anota as ligacoes de leitura do jogo */
#define MOD_OP_SEM_VR 16u                   /* troca tudo menos as funcoes de VR */
#define MOD_OP_VR_RECUSA 32u                /* as de VR trocadas, mas ligar o headset da erro */
#define MOD_OP_SO_ENTRADA 64u               /* para na entrada e solta, sem por o modulo */
#define MOD_OP_SOZINHO 1024u                /* o residente escolhe uma das de cima a cada abertura */
#define MOD_OP_PTRACE 128u                 /* a entrada antiga, por ptrace */
#define MOD_OP_SEM_SOM 256u                 /* nao troca as funcoes de som do jogo (teste do Synapse preso no som) */
#define MOD_OP_POUPA 2048u                  /* FrameFive: take less memory from this game, and note what the system refuses it (Saints & Sinners) */
#define MOD_OP_ELASTICO 4096u               /* FrameFive: the beat waits a moment for a late picture (elastico.h) */
#define MOD_OP_OLHAR 8192u                  /* FrameFive: this game gets the player's real eyes (Horizon) */
#define MOD_OP_SEM_TROCAS 8u                /* o modulo entra, mas nenhuma funcao e trocada */
#define MOD_VAZIAS   64                      /* respostas para funcoes VR que nao conhecemos */

typedef struct { uint64_t lib, nome, vaga; } mod_importa;      /* o residente escreve em *vaga */
typedef struct {
    uint64_t nid, nome, funcao;
    uint64_t real;                   /* vaga com a funcao verdadeira, 0 = nao precisa dela */
} mod_troca;
typedef struct {
    uint64_t escrito;                /* bytes ja escritos; ficam os ultimos MOD_LOG */
    uint32_t trava;
    uint32_t pedido, feito;          /* o modulo pede nova passada nas tabelas; o residente confirma */
    uint32_t vazias;                 /* quantas respostas vazias ja tem dono */
    uint32_t quadros_vr, flips_tv, perguntas;   /* o que o jogo ja fez: imagens ao headset, a TV, "tem headset?" */
    uint32_t tem_espelho;            /* do residente: o jogo pede memoria para o espelho da TV (GetMirroringDisplayBuffer...) */
    /* o jogo quebrou: 0 nada, 1 o modulo escreveu e espera, 2 o residente ja anotou */
    _Alignas(8) uint32_t queda;
    uint32_t queda_sinal;
    uint64_t queda_end, queda_r[25];  /* mcontext do FreeBSD: 1 rdi 2 rsi 3 rdx 4 rcx 5 r8 6 r9 7 rax 8 rbx 9 rbp 10..15 r10..r15 20 rip 23 rsp */
    char     vazia[MOD_VAZIAS][48];  /* o nome ou o NID que cada uma atende */
    char     log[MOD_LOG];
} mod_conversa;
typedef struct {
    uint64_t magica;
    uint64_t importa, trocas, conversa, iniciar, retomar, livre, vazias;   /* vazias: MOD_VAZIAS enderecos de funcao */
    uint64_t abertura, abertura_real;   /* abertura.h: a nossa funcao, e a vaga com a do jogo */
    uint32_t nimporta, ntrocas;
    uint32_t pc_ip;                  /* do residente: ordem da rede */
    uint32_t opcoes;                 /* chaves de teste, MOD_OP_* */
} mod_cabecalho;
