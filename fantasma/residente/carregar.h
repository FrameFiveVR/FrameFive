/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * As contas do residente que nao precisam do console: preparar o modulo para o
 * endereco dele no jogo e ler a tabela de importacao. O teste no PC usa as mesmas.
 * Metodo do Ghost VR (ps4/payload/main.c: load_agent, add_module_imports). */
#pragma once
#include "../modulo/comum.h"

#include <elf.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define CAR_PAGINA 0x4000ull
#define CAR_JUMP_SLOT 7              /* o FreeBSD e o Linux dao nomes diferentes */

typedef struct {
    uint8_t *copia;                  /* a imagem do modulo, ja no endereco `base` */
    size_t tam;
    uint64_t base, cabecalho;        /* cabecalho: deslocamento na copia */
} car_modulo;

static inline const Elf64_Phdr *car_ph(const uint8_t *elf, int i)
{
    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)elf;
    return (const Elf64_Phdr *)(elf + eh->e_phoff) + i;
}

static inline size_t car_tamanho(const uint8_t *elf)
{
    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)elf;
    uint64_t fim = 0;
    for (int i = 0; i < eh->e_phnum; i++)
        if (car_ph(elf, i)->p_type == PT_LOAD && car_ph(elf, i)->p_vaddr + car_ph(elf, i)->p_memsz > fim)
            fim = car_ph(elf, i)->p_vaddr + car_ph(elf, i)->p_memsz;
    return (size_t)((fim + CAR_PAGINA - 1) & ~(CAR_PAGINA - 1));
}

/* 0 = pronto em m->copia; senao o motivo. O modulo e ligado a partir do endereco 0. */
static inline const char *car_preparar(const uint8_t *elf, uint64_t base, car_modulo *m)
{
    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)elf;
    const Elf64_Shdr *sh = (const Elf64_Shdr *)(elf + eh->e_shoff);
    m->base = base;
    m->cabecalho = 0;
    m->tam = car_tamanho(elf);
    m->copia = calloc(1, m->tam);
    if (!m->copia)
        return "sem memoria";
    for (int i = 0; i < eh->e_phnum; i++) {
        const Elf64_Phdr *p = car_ph(elf, i);
        if (p->p_type == PT_LOAD)
            memcpy(m->copia + p->p_vaddr, elf + p->p_offset, p->p_filesz);
    }
    uint64_t cab = 0;
    for (int i = 0; i < eh->e_shnum; i++) {
        if (sh[i].sh_type == SHT_RELA)
            for (size_t k = 0; k < sh[i].sh_size / sizeof(Elf64_Rela); k++) {
                const Elf64_Rela *r = (const Elf64_Rela *)(elf + sh[i].sh_offset) + k;
                if (ELF64_R_TYPE(r->r_info) != R_X86_64_RELATIVE || r->r_offset + 8 > m->tam)
                    return "relocacao inesperada";
                const uint64_t v = base + (uint64_t)r->r_addend;
                memcpy(m->copia + r->r_offset, &v, 8);
            }
        if (sh[i].sh_type == SHT_SYMTAB)
            for (size_t k = 0; k < sh[i].sh_size / sizeof(Elf64_Sym); k++) {
                const Elf64_Sym *s = (const Elf64_Sym *)(elf + sh[i].sh_offset) + k;
                if (!strcmp((const char *)elf + sh[sh[i].sh_link].sh_offset + s->st_name, "fan_cabecalho"))
                    cab = s->st_value;
            }
    }
    if (!cab || cab + sizeof(mod_cabecalho) > m->tam || ((mod_cabecalho *)(m->copia + cab))->magica != MOD_MAGICA)
        return "sem cabecalho";
    m->cabecalho = cab;
    return NULL;
}

static inline void *car_na_copia(const car_modulo *m, uint64_t endereco) { return m->copia + (endereco - m->base); }

/* -- a tabela de importacao --------------------------------------------------- */
/* lib: o numero da biblioteca de onde vem, que so vale dentro do mesmo programa (base); num: a posicao na tabela dos
 * saltos (saltos.h), -1 se a funcao nao e chamada por salto */
typedef struct { char nid[12], lib[8]; uint64_t vaga, base; int32_t num; } car_vaga;
typedef struct { car_vaga *v; size_t n, cabem; } car_lista;

/* Junta as vagas de uma tabela de relocacoes. Os compiladores livres poem as
 * funcoes em GLOB_DAT (rela), os da Sony em JUMP_SLOT (jmprel): le as duas.
 * Devolve quantas entraram, -1 se a tabela nao faz sentido. */
static inline int car_vagas(car_lista *l, uint64_t base, const uint8_t *sym, size_t tsym, const char *str, size_t tstr,
                            const uint8_t *rela, size_t trela)
{
    if (trela % sizeof(Elf64_Rela) || !tstr)
        return -1;
    int n = 0;
    for (size_t k = 0; k < trela / sizeof(Elf64_Rela); k++) {
        Elf64_Rela r;
        memcpy(&r, rela + k * sizeof r, sizeof r);
        const uint64_t tipo = ELF64_R_TYPE(r.r_info), is = ELF64_R_SYM(r.r_info);
        if (tipo == R_X86_64_RELATIVE)
            continue;
        if (tipo != CAR_JUMP_SLOT && tipo != R_X86_64_GLOB_DAT && (tipo != R_X86_64_64 || r.r_addend))
            continue;
        if (!is || (is + 1) * sizeof(Elf64_Sym) > tsym)
            continue;
        Elf64_Sym s;
        memcpy(&s, sym + is * sizeof s, sizeof s);
        if (s.st_name >= tstr)
            continue;
        const char *nome = str + s.st_name;
        const size_t resto = tstr - s.st_name;
        size_t c = 0;
        while (c < resto && nome[c] && nome[c] != '#')
            c++;
        if (c != 11)                 /* todo NID tem 11 letras */
            continue;
        if (l->n == l->cabem) {
            const size_t mais = l->cabem ? l->cabem * 2 : 1024;
            car_vaga *v = realloc(l->v, mais * sizeof *v);
            if (!v)
                return -1;
            l->v = v;
            l->cabem = mais;
        }
        memcpy(l->v[l->n].nid, nome, 11);
        l->v[l->n].nid[11] = 0;
        size_t d = 0;
        for (; d < sizeof l->v[0].lib - 1 && c + 1 + d < resto && nome[c] && nome[c + 1 + d] && nome[c + 1 + d] != '#'; d++)
            l->v[l->n].lib[d] = nome[c + 1 + d];
        l->v[l->n].lib[d] = 0;
        l->v[l->n].base = base;
        l->v[l->n].num = tipo == CAR_JUMP_SLOT ? (int32_t)k : -1;
        l->v[l->n++].vaga = base + r.r_offset;
        n++;
    }
    return n;
}

/* A troca que cuida deste NID, ou NULL. */
static inline const mod_troca *car_troca(const car_modulo *m, const char *nid)
{
    const mod_cabecalho *c = (const mod_cabecalho *)(m->copia + m->cabecalho);
    const mod_troca *t = car_na_copia(m, c->trocas);
    for (uint32_t i = 0; i < c->ntrocas; i++)
        if (!memcmp(car_na_copia(m, t[i].nid), nid, 12))
            return t + i;
    return NULL;
}

/* Vem da mesma biblioteca que alguma funcao sceHmd2 ou sceVrTracker2 conhecida? */
static inline int car_irma_de_vr(const car_modulo *m, const car_lista *l, const car_vaga *g)
{
    if (!g->lib[0])
        return 0;
    for (size_t i = 0; i < l->n; i++) {
        if (l->v[i].base != g->base || strcmp(l->v[i].lib, g->lib))
            continue;
        const mod_troca *t = car_troca(m, l->v[i].nid);
        const char *n = t ? car_na_copia(m, t->nome) : "";
        if (!strncmp(n, "sceHmd2", 7) || !strncmp(n, "sceVrTracker2", 13))
            return 1;
    }
    return 0;
}

/* Um endereco de funcao ja ligada (e nao um resto de ligacao por fazer). */
static inline int car_ligada(uint64_t v) { return v >= 0x10000 && v >> 47 == 0; }
