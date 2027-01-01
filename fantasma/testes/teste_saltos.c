/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * Os saltos que a copia do jogo pula (residente/saltos.h). Com um programa de verdade no argumento (ligado com
 * -z lazy e saltos classicos), usa a tabela que o ligador escreveu; sem ele, uma montada aqui. */
#include "../residente/saltos.h"
#include <stdio.h>

static int ruins;
#define CONFERE(c, ...) do { const int ok_ = (c); ruins += !ok_; printf(ok_ ? "ok    " : "ERRO  "); printf(__VA_ARGS__); puts(""); } while (0)

static void salto(uint8_t *b, uint64_t base, uint64_t plt, uint32_t n, uint64_t vaga)
{
    const uint64_t a = plt + 16 * (n + 1ull);
    const int32_t d = (int32_t)(vaga - (a + 6)), v = (int32_t)(plt - (a + 16));
    uint8_t *p = b + (a - base);
    p[0] = 0xff, p[1] = 0x25, p[6] = 0x68, p[11] = 0xe9;
    memcpy(p + 2, &d, 4), memcpy(p + 7, &n, 4), memcpy(p + 12, &v, 4);
}

int main(int argc, char **argv)
{
    enum { N = 300, TEXTO = 0x40000 };
    const uint64_t base = 0x7044bc000, plt = base + 0x30000, got = base + 0x44000;
    static uint8_t b[TEXTO];
    uint64_t vagas[N] = {0};
    uint8_t certo[8];
    for (int i = 0; i < TEXTO; i++)
        b[i] = (uint8_t)(i * 2654435761u >> 13);
    CONFERE(sal_comeco(b, TEXTO, base, base, vagas, 0) == 0, "sem vagas, nada");
    for (int i = 0; i < N; i++)
        salto(b, base, plt, (uint32_t)i, vagas[i] = got + 24 + 8ull * (unsigned)i);
    CONFERE(sal_comeco(b, TEXTO, base, base, vagas, N) == plt, "acha a tabela no meio do codigo");
    /* so um pedaco, comecando no meio da tabela */
    CONFERE(sal_comeco(b + 0x30800, 0x400, base + 0x30800, base, vagas, N) == plt, "acha por um pedaco do meio");
    vagas[5] += 8;
    CONFERE(sal_comeco(b + 0x30060, 16, base + 0x30060, base, vagas, N) == 0, "vaga que nao confere: recusa");
    vagas[5] -= 8;
    uint8_t *p = b + 0x30000 + 16 * 43;
    const uint64_t onde = plt + 16 * 43;
    uint8_t bom[16];
    memcpy(bom, p, 16);
    CONFERE(sal_conferir(p, onde, vagas[42], 42, certo) == 0, "salto certo fica como esta");
    memcpy(p, "\x31\xc0\xc3\x90\x90\x90", 6);          /* xor eax,eax; ret */
    CONFERE(sal_conferir(p, onde, vagas[42], 42, certo) == 1, "salto pulado e reconhecido");
    memcpy(p, certo, 8);
    CONFERE(!memcmp(p, bom, 16), "volta byte a byte ao original");
    memcpy(p, "\xe9\x01\x02\x03\x04\x90", 6);          /* pula para outro codigo */
    CONFERE(sal_conferir(p, onde, vagas[42], 42, certo) == 1 && !memcmp(certo, bom, 8), "desvio para outro codigo tambem");
    CONFERE(sal_conferir(p, onde, vagas[42], 41, certo) == -1, "numero diferente: nao mexe");
    p[6] = 0x90;
    CONFERE(sal_conferir(p, onde, vagas[42], 42, certo) == -1, "sem o numero: nao mexe");
    memcpy(p, "\xb8\x01\x00\x00\x00\xc3", 6);
    CONFERE(sal_comeco(b, TEXTO, base, base, vagas, N) == plt, "acha a tabela mesmo com um salto estragado");

    if (argc > 1) {                  /* um ELF de verdade: le as tabelas dele com o mesmo leitor do residente */
        FILE *f = fopen(argv[1], "rb");
        static uint8_t e[64 << 20], im[64 << 20];
        const size_t t = f ? fread(e, 1, sizeof e, f) : 0;
        if (f) fclose(f);
        CONFERE(t > sizeof(Elf64_Ehdr), "%s lido", argv[1]);
        const Elf64_Ehdr *eh = (const Elf64_Ehdr *)e;
        uint64_t d[40] = {0}, cod = 0, fim = 0;
        for (int i = 0; i < eh->e_phnum; i++) {
            const Elf64_Phdr *h = car_ph(e, i);
            if (h->p_type == PT_LOAD) memcpy(im + h->p_vaddr, e + h->p_offset, h->p_filesz);
            if (h->p_type == PT_LOAD && h->p_flags & PF_X) cod = h->p_vaddr, fim = cod + h->p_filesz;
        }
        for (int i = 0; i < eh->e_phnum; i++)
            if (car_ph(e, i)->p_type == PT_DYNAMIC)
                for (const Elf64_Dyn *y = (const Elf64_Dyn *)(im + car_ph(e, i)->p_vaddr); y->d_tag; y++)
                    if (y->d_tag < 40) d[y->d_tag] = y->d_un.d_val;
        const size_t n = d[DT_PLTRELSZ] / sizeof(Elf64_Rela);
        const Elf64_Rela *r = (const Elf64_Rela *)(im + d[DT_JMPREL]);
        uint64_t *v = calloc(n + 1, 8);
        for (size_t i = 0; i < n; i++) v[i] = r[i].r_offset;
        cod &= ~15ull;
        const uint64_t c = sal_comeco(im + cod, fim - cod, cod, 0, v, n);
        size_t bons = 0;
        for (size_t i = 0; c && i < n; i++)
            bons += sal_conferir(im + c + 16 * (i + 1), c + 16 * (i + 1), v[i], (uint32_t)i, certo) == 0;
        CONFERE(n && c && bons == n, "programa de verdade: tabela em 0x%llx, %zu de %zu saltos conferem", (unsigned long long)c, bons, n);
        free(v);
    }
    printf("%d erros\n", ruins);
    return ruins != 0;
}
