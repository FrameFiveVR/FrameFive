/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md */
/* A porta: entrar no jogo sem ptrace.
 *
 * Um jogo que foi parado por ptrace na largada, mesmo solto logo depois, fica preso na leitura
 * rapida de arquivos (visto no No Man's Sky). Por isso este codigo vai por cima das primeiras
 * instrucoes do jogo; a linha principal chega nele e fica atendendo os nossos pedidos, um por
 * vez. No fim ela passa para o nosso modulo (mod_retomar), o comeco do jogo volta a ser o dele,
 * e so entao ela segue de la, com todos os registradores como estavam. */
#pragma once
#include <stdint.h>
#include <string.h>

typedef struct {
    uint64_t chegou;                 /* PORTA_AQUI quando a linha do jogo esta na porta */
    uint64_t funcao;                 /* o pedido; volta a 0 quando foi atendido */
    uint64_t arg[6];
    uint64_t rc;
    uint64_t pilha;                  /* para mod_retomar */
} porta_caixa;
#define PORTA_AQUI 0x52494d5141ull
#define PORTA_ONDE 0x1122334455667788ull   /* no codigo: trocado pelo endereco da caixa */

extern const uint8_t porta_ini[], porta_fim[];
__asm__(
    ".section .rodata\n.balign 16\n.globl porta_ini, porta_fim\nporta_ini:\n"
    "  pushq %rax\n"                 /* lugar do endereco de volta */
    "  pushq %rax\n  pushq %rcx\n  pushq %rdx\n  pushq %rbx\n  pushq %rbp\n  pushq %rsi\n  pushq %rdi\n"
    "  pushq %r8\n  pushq %r9\n  pushq %r10\n  pushq %r11\n  pushq %r12\n  pushq %r13\n  pushq %r14\n  pushq %r15\n"
    "  pushfq\n"
    "  leaq porta_ini(%rip), %rax\n"
    "  movq %rax, 128(%rsp)\n"
    "  cld\n"
    "  movq %rsp, %rbp\n"
    "  andq $-16, %rsp\n"
    "  movabsq $0x1122334455667788, %rbx\n"
    "  pushq (%rbx)\n  pushq 8(%rbx)\n  pushq 72(%rbx)\n  pushq 64(%rbx)\n"   /* o que havia na caixa */
    "  leaq -32(%rsp), %rsp\n"
    "  movq $0, 8(%rbx)\n"
    "  movq %rbp, 72(%rbx)\n"
    "  movq %rsp, 64(%rbx)\n"
    "  movabsq $0x52494d5141, %rax\n"
    "  movq %rax, (%rbx)\n"
    "1: pause\n"
    "  movq 8(%rbx), %rax\n"
    "  testq %rax, %rax\n"
    "  jz 1b\n"
    "  movq 16(%rbx), %rdi\n  movq 24(%rbx), %rsi\n  movq 32(%rbx), %rdx\n"
    "  movq 40(%rbx), %rcx\n  movq 48(%rbx), %r8\n  movq 56(%rbx), %r9\n"
    "  callq *%rax\n"
    "  movq %rax, 64(%rbx)\n"
    "  movq $0, 8(%rbx)\n"
    "  jmp 1b\n"
    "porta_fim:\n.previous\n");

/* O que havia na caixa antes: `c` como foi lida na chegada, `p` as 8 palavras em c->rc (a pilha). */
static inline void porta_antes(const porta_caixa *c, const uint64_t p[8], porta_caixa *era)
{
    *era = *c;
    era->rc = p[4], era->pilha = p[5], era->funcao = p[6], era->chegou = p[7];
}
static inline size_t porta_codigo(uint8_t *o, uint64_t caixa)
{
    const size_t n = (size_t)(porta_fim - porta_ini);
    const uint64_t marca = PORTA_ONDE;
    memcpy(o, porta_ini, n);
    for (size_t i = 0; i + 8 <= n; i++)
        if (!memcmp(o + i, &marca, 8))
            memcpy(o + i, &caixa, 8);
    return n;
}
