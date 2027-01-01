/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * NexoVR-PS5.elf, um payload: fica esperando um jogo de PS VR2 abrir e
 * coloca o modulo dentro dele, parado na primeira instrucao. Serve para qualquer
 * jogo com a marca de PS VR2 no param.json; os outros nem sao tocados.
 *
 * So escreve na memoria do jogo aberto: nada em arquivo de jogo, de sistema ou no
 * kernel. Fechou o jogo, acabou. Sai quando aparece /data/nexovr/residente.sair.
 * Log: /data/nexovr/residente.log.
 *
 * Como entrar num jogo e ler as tabelas dele: Ghost VR (ps4/payload/main.c, pt.c
 * do elfldr de John Tornblom), GPL-3.0-or-later. */
#include "captura_troca.h"
#include "vr1.h"
#include "saltos.h"
#include "mascara.h"
#include "../modulo/abertura.h"
#include "porta.h"
#include "pt.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <ps5/kernel.h>
#include "cabo.h"

#define PASTA "/data/nexovr"
#define PASTA_ANTIGA "/data/fantasma"        /* o nome antigo: vira PASTA na primeira vez */
#include "versao.h"
#define PORTA_ACHAR 47363                    /* UDP: o app do Quest se anuncia na rede */
#define SAIR  PASTA "/residente.sair"
#define FOTO  PASTA "/residente.foto"         /* criar este arquivo pede um raio-X */
#define VIVO  PASTA "/residente.pid"
#define DENTRO PASTA "/residente.dentro"     /* "pid base cabecalho" do modulo no jogo aberto */
#define MARCA_VR2 0x400u                     /* attribute3: o jogo usa o PS VR2 */
#define ESPERA_ENTRADA_MS 60000

extern const uint8_t modulo_elf[];
__asm__(".section .rodata\n.global modulo_elf\n.balign 16\nmodulo_elf:\n.incbin \"build/modulo/modulo.elf\"\n.previous\n");

int sceKernelGetAppInfo(pid_t pid, void *info);

static FILE *s_log;
static int s_falta_arquivo;                  /* o jogo aberto nao achou um arquivo sem o qual nao roda */
static uint32_t s_pc;
static car_modulo s_m;
static uint32_t s_opcoes;                    /* chaves de teste, MOD_OP_* */

static uint64_t agora_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

void diga(const char *f, ...) __attribute__((format(printf, 1, 2)));
void diga(const char *f, ...)
{
    if (!s_log)
        return;
    const uint64_t t = agora_ms();
    fprintf(s_log, "[%llu.%03llu] ", (unsigned long long)(t / 1000), (unsigned long long)(t % 1000));
    va_list ap;
    va_start(ap, f);
    vfprintf(s_log, f, ap);
    va_end(ap);
    fputc('\n', s_log);
    fflush(s_log);
}

extern volatile int biblioteca_recado;   /* biblioteca.c: tells the app why the game closed */
void aviso(const char *f, ...) __attribute__((format(printf, 1, 2)));
void aviso(const char *f, ...)
{
    typedef struct { char r[45], texto[3075]; } pedido;
    int sceKernelSendNotificationRequest(int, pedido *, size_t, int);
    static pedido p;
    memset(&p, 0, sizeof p);
    va_list ap;
    va_start(ap, f);
    vsnprintf(p.texto, sizeof p.texto, f, ap);
    va_end(ap);
    diga("aviso: %s", p.texto);
    sceKernelSendNotificationRequest(0, &p, sizeof p, 0);
}

static int existe(const char *c) { struct stat s; return stat(c, &s) == 0; }

/* -- ler e escrever no jogo ----------------------------------------------------- */
static int ler(pid_t pid, uint64_t de, void *para, size_t n) { return kernel_proc_copyout(pid, (intptr_t)de, para, n); }
static int escrever(pid_t pid, uint64_t para, const void *de, size_t n) { return kernel_proc_copyin(pid, de, (intptr_t)para, n); }

/* O mesmo, para codigo: a pagina pode precisar ser liberada antes. */
static int escrever_codigo(pid_t pid, uint64_t para, const void *v, size_t n)
{
    uint8_t li[512];
    if (n > sizeof li)
        return -1;
    if (escrever(pid, para, v, n) == 0 && ler(pid, para, li, n) == 0 && !memcmp(li, v, n))
        return 0;
    const intptr_t pg = (intptr_t)(para & ~(CAR_PAGINA - 1));
    const size_t tam = (size_t)(((para + n + CAR_PAGINA - 1) & ~(CAR_PAGINA - 1)) - (uint64_t)pg);
    const int era = kernel_get_vmem_protection(pid, pg, tam);
    if (era < 0 || kernel_mprotect(pid, pg, tam, PROT_READ | PROT_WRITE | PROT_EXEC))
        return -1;
    const int rc = escrever(pid, para, v, n);
    kernel_mprotect(pid, pg, tam, era);
    return rc == 0 && ler(pid, para, li, n) == 0 && !memcmp(li, v, n) ? 0 : -1;
}

static uint64_t achar(pid_t pid, const char *lib, const char *nome)
{
    uint32_t h = 0;
    if (kernel_dynlib_handle(pid, lib, &h) != 0)
        return 0;
    return (uint64_t)kernel_dynlib_dlsym(pid, h, nome);
}

/* -- os modulos do jogo, na lista do kernel --------------------------------------- */
typedef struct { uint64_t handle, base, texto, secoes; char caminho[200]; } biblioteca;

/* f devolve 1 para parar. Objeto: +0 proximo, +8 caminho, +0x28 handle, +0x30 base, +0x148 secoes. */
static int cada_biblioteca(pid_t pid, int (*f)(const biblioteca *, void *), void *x)
{
    const intptr_t proc = kernel_get_proc(pid);
    uint64_t obj = 0;
    if (!proc || kernel_copyout(proc + 0x3e8, &obj, 8) != 0 || !obj)
        return -1;
    for (int i = 0; obj && i < 400; i++) {
        uint64_t o[0x150 / 8];
        if (kernel_copyout((intptr_t)obj, o, sizeof o) != 0)
            return -1;
        biblioteca b = {.handle = o[5], .base = o[6], .texto = o[8], .secoes = o[0x148 / 8]};
        if (o[1])
            kernel_copyout((intptr_t)o[1], b.caminho, sizeof b.caminho - 1);
        if (f(&b, x))
            return 1;
        obj = o[0];
    }
    return 0;
}

static void *copiar(uint64_t de, uint64_t n)
{
    if (de >> 48 != 0xffff || !n || n > 64u << 20)
        return NULL;
    uint8_t *p = malloc(n + 1);
    if (p && kernel_copyout((intptr_t)de, p, n) != 0) {
        free(p);
        return NULL;
    }
    if (p)
        p[n] = 0;
    return p;
}

/* As secoes de ligacao: +0x28 simbolos, +0x38 nomes, +0x48 jmprel, +0x58 rela, cada um com o tamanho a seguir. */
typedef struct { uint8_t *sym, *str, *jr, *ra; uint64_t tsym, tstr, tjr, tra; } ligacao;
static int ler_ligacao(uint64_t secoes, ligacao *l)
{
    uint64_t s[0x68 / 8];
    memset(l, 0, sizeof *l);
    if (secoes >> 48 != 0xffff || kernel_copyout((intptr_t)secoes, s, sizeof s) != 0)
        return -1;
    l->tsym = s[6], l->tstr = s[8], l->tjr = s[10], l->tra = s[12];
    l->sym = copiar(s[5], l->tsym);
    l->str = copiar(s[7], l->tstr);
    l->jr = copiar(s[9], l->tjr);
    l->ra = copiar(s[11], l->tra);
    return l->sym && l->str ? 0 : -1;
}
static void soltar(ligacao *l) { free(l->sym); free(l->str); free(l->jr); free(l->ra); }

/* -- as vagas do jogo e as funcoes de VR das bibliotecas da Sony -------------------- */
static struct {
    car_lista vagas;
    uint64_t vistas[96];             /* bibliotecas ja lidas, pelo endereco das secoes */
    int nvistas;
    char (*vr)[12];                  /* NIDs que libSceHmd2 e libSceVrTracker2 oferecem */
    int nvr;
    int eboot;
    int menu;                        /* o No Man's Sky ja passou da abertura */
    size_t olhadas;                  /* vagas ja examinadas por achar_irmas */
    struct { uint64_t base; char lib[8]; size_t n; int vr; } sabe[256];   /* achar_irmas: cada biblioteca, de VR ou nao */
    size_t nsabe;
    struct { uint64_t base, comeco; int olhada; } salta[96];   /* a tabela de saltos de cada programa do jogo */
    int nsalta;
    uint32_t salta_ms;
} s_t;

static void esquecer(void)
{
    free(s_t.vagas.v);
    free(s_t.vr);
    memset(&s_t, 0, sizeof s_t);
}

static int olhar(const biblioteca *b, void *x)
{
    (void)x;
    const char *nome = strrchr(b->caminho, '/');
    nome = nome ? nome + 1 : b->caminho;
    const int do_jogo = b->handle == 0 || strstr(b->caminho, "app0");
    const int de_vr = !strncmp(nome, "libSceHmd2", 10) || !strncmp(nome, "libSceVrTracker2", 16);
#ifdef FAN_TV120
    /* Teste: na biblioteca de video so a pergunta da ficha do jogo (sceKernelGetAppInfo) passa pelo modulo */
    if (!strcmp(nome, "libSceVideoOut.sprx")) {
        for (int i = 0; i < s_t.nvistas; i++)
            if (s_t.vistas[i] == b->secoes)
                return 0;
        ligacao l;
        if (s_t.nvistas < 96 && ler_ligacao(b->secoes, &l) == 0) {
            s_t.vistas[s_t.nvistas++] = b->secoes;
            car_lista t = {0};
            if (l.jr) car_vagas(&t, b->base, l.sym, l.tsym, (char *)l.str, l.tstr, l.jr, l.tjr);
            if (l.ra) car_vagas(&t, b->base, l.sym, l.tsym, (char *)l.str, l.tstr, l.ra, l.tra);
            int achou = 0;
            for (size_t k = 0; k < t.n; k++)
                if (!strcmp(t.v[k].nid, "G-MYv5erXaU")) {
                    if (s_t.vagas.n == s_t.vagas.cabem) {
                        const size_t mais = s_t.vagas.cabem ? s_t.vagas.cabem * 2 : 1024;
                        car_vaga *v = realloc(s_t.vagas.v, mais * sizeof *v);
                        if (!v) break;
                        s_t.vagas.v = v;
                        s_t.vagas.cabem = mais;
                    }
                    s_t.vagas.v[s_t.vagas.n++] = t.v[k];
                    achou++;
                }
            diga("video: %s pede a ficha do jogo em %d lugar(es) (de %zu)", nome, achou, t.n);
            free(t.v);
            soltar(&l);
        }
        return 0;
    }
#endif
    if (!do_jogo && !de_vr)
        return 0;
    for (int i = 0; i < s_t.nvistas; i++)
        if (s_t.vistas[i] == b->secoes)
            return 0;
    if (s_t.nvistas == 96)
        return 0;
    ligacao l;
    if (ler_ligacao(b->secoes, &l) == 0) {
        s_t.vistas[s_t.nvistas++] = b->secoes;
        s_t.menu |= !strncmp(nome, "PlayFabCore", 11);
        if (do_jogo) {
            const int a = l.jr ? car_vagas(&s_t.vagas, b->base, l.sym, l.tsym, (char *)l.str, l.tstr, l.jr, l.tjr) : 0;
            const int c = l.ra ? car_vagas(&s_t.vagas, b->base, l.sym, l.tsym, (char *)l.str, l.tstr, l.ra, l.tra) : 0;
            diga("do jogo: %s base 0x%llx, importa %d + %d", nome, (unsigned long long)b->base, a, c);
            if (a > 0 && s_t.nsalta < 96)
                s_t.salta[s_t.nsalta++].base = b->base;
            if (b->handle == 0)
                s_t.eboot = a > 0 || c > 0;
        } else {
            char (*v)[12] = realloc(s_t.vr, (size_t)(s_t.nvr + (int)(l.tsym / sizeof(Elf64_Sym))) * 12);
            const int antes = s_t.nvr;
            if (v)
                s_t.vr = v;
            for (size_t k = 1; v && (k + 1) * sizeof(Elf64_Sym) <= l.tsym; k++) {
                const Elf64_Sym *y = (const Elf64_Sym *)l.sym + k;
                if (!y->st_value || !y->st_shndx || y->st_name + 12 > l.tstr)
                    continue;
                memcpy(s_t.vr[s_t.nvr], l.str + y->st_name, 11);
                s_t.vr[s_t.nvr++][11] = 0;
            }
            diga("da Sony: %s oferece %d funcoes", nome, s_t.nvr - antes);
        }
    }
    soltar(&l);
    return 0;
}

static int e_de_vr(const char *nid)
{
    for (int i = 0; i < s_t.nvr; i++)
        if (!strcmp(s_t.vr[i], nid))
            return 1;
    return 0;
}

/* Funcoes de VR que o modulo nao conhece, pela biblioteca de onde o jogo as pede. */
static void achar_irmas(void)
{
    for (; s_t.olhadas < s_t.vagas.n; s_t.olhadas++) {
        const car_vaga *g = s_t.vagas.v + s_t.olhadas;
        if (!g->lib[0])
            continue;
        /* a resposta e da biblioteca inteira: uma vez por biblioteca (por funcao levava ~10 s, com o jogo parado) */
        size_t q = 0;
        while (q < s_t.nsabe && (s_t.sabe[q].base != g->base || strcmp(s_t.sabe[q].lib, g->lib) || s_t.sabe[q].n != s_t.vagas.n))
            q++;
        int vr;
        if (q < s_t.nsabe)
            vr = s_t.sabe[q].vr;
        else {
            vr = car_irma_de_vr(&s_m, &s_t.vagas, g);
            if (s_t.nsabe == sizeof s_t.sabe / sizeof s_t.sabe[0])
                s_t.nsabe = 0;
            s_t.sabe[s_t.nsabe].base = g->base;
            memcpy(s_t.sabe[s_t.nsabe].lib, g->lib, sizeof g->lib);
            s_t.sabe[s_t.nsabe].n = s_t.vagas.n;
            s_t.sabe[s_t.nsabe++].vr = vr;
        }
        if (!vr || car_troca(&s_m, g->nid) || e_de_vr(g->nid))
            continue;
        char (*v)[12] = realloc(s_t.vr, (size_t)(s_t.nvr + 1) * 12);
        if (!v)
            return;
        s_t.vr = v;
        memcpy(v[s_t.nvr++], g->nid, 12);
        diga("funcao de VR sem resposta nossa: %s", g->nid);
    }
}

/* Um endereco de resposta vazia para uma funcao de VR desconhecida. */
static uint64_t vazia(pid_t pid, const char *nid)
{
    const mod_cabecalho *c = (const mod_cabecalho *)(s_m.copia + s_m.cabecalho);
    const uint64_t *f = car_na_copia(&s_m, c->vazias), onde = c->conversa + offsetof(mod_conversa, vazia);
    uint32_t n = 0;
    static char v[MOD_VAZIAS][48];
    if (ler(pid, c->conversa + offsetof(mod_conversa, vazias), &n, 4) != 0 || ler(pid, onde, v, sizeof v) != 0)
        return 0;
    for (uint32_t i = 0; i < n && i < MOD_VAZIAS; i++)
        if (!strcmp(v[i], nid))
            return f[i];
    if (n >= MOD_VAZIAS)
        return f[MOD_VAZIAS - 1];
    escrever(pid, onde + n * 48, nid, 12);
    n++;
    escrever(pid, c->conversa + offsetof(mod_conversa, vazias), &n, 4);
    return f[n - 1];
}

/* FrameFive: The Walking Dead: Saints & Sinners plays only part of its sounds (no voices, no shots). For that game alone we
 * take less memory, note what the system refuses it, and which sound functions it uses. Every other game: as before. */
/* The 7th Guest VR leaves little too: 102 MiB before we take our 96. */
static int poupa_este(const char *titulo) { return !strcmp(titulo, "PPSA13640") || !strcmp(titulo, "PPSA13639") || !strcmp(titulo, "PPSA17019"); }
static int so_poupa(const char *nome)
{
    return !strncmp(nome, "sceAjm", 6) || !strncmp(nome, "sceKernelAllocate", 17) || strstr(nome, "FlexibleMemory") || !strcmp(nome, "sceKernelBatchMap") ||
           !strcmp(nome, "sceKernelAprSubmitCommandBuffer") || !strcmp(nome, "sceKernelAprSubmitCommandBufferAndGetId");
}
static const char *const k_sons[][2] = {
    {"ZIXln2K3XMk", "sceAcmContextCreate"},
    {"tW9W+CAG4FE", "sceAcmBatchStartBuffer"},
    {"8fe55ktlNVo", "sceAcmBatchStartBuffers"},
    {"RLN3gRlXJLE", "sceAcmBatchWait"},
    {"UmCvjSmuZIw", "sceAudio3dInitialize"},
    {"XeDDK0xJWQA", "sceAudio3dPortOpen"},
    {"UHFOgVNz0kk", "sceAudio3dPortCreate"},
    {"DxGyV8dtOR8", "sceAudioOut2ContextBedWrite"},
    {"9-fQVDsnM94", "sceAudioOut2PortCreateEx"},
    {"gatEUKG+Ea4", "sceAudioOut2PortGetState"},
    {"bkBN+CMLwRc", "sceAudioOut2GetSystemState"},
    {"DImz2Ft9E2g", "sceAudioOut2GetSpeakerInfo"},
    {"+k91hoTuoA8", "sceAudioOut2SpeakerArrayCreate"},
    {"XHl38ZNknbs", "sceAudioOut2MasteringInit"},
    {"xywYcRB7nbQ", "sceAudioOut2UserCreate"},
    {"koBbCMvOKWw", "sceNgs2SystemCreate"},
    {"6PZue-cR-EY", "sceAudiodec2CreateDecoder"},
    {"O3f1sLMWRvs", "sceAudiodecCreateDecoder"},
    {"dl+4eHSzUu4", "sceAjmInitialize"},
    {"fFFkk0xfGWs", "sceAjmBatchStartBuffer"},
    {"39WxhR-ePew", "sceAjmBatchJobDecode"},
    {"9TrhuGzberQ", "sceVoiceInit"},
    {"5NE8Sjc7VC8", "sceAudioInOpen"},
    {"aNEqtSHdUSo", "sceAudioPropagationSystemCreate"},
};
static void dizer_sons(void)
{
    for (size_t i = 0; i < sizeof k_sons / sizeof k_sons[0]; i++)
        for (size_t k = 0; k < s_t.vagas.n; k++)
            if (!strncmp(s_t.vagas.v[k].nid, k_sons[i][0], 11)) {
                diga("som: o jogo usa %s", k_sons[i][1]);
                break;
            }
}

/* A tabela de saltos do programa em `base`, procurada uma vez, do fim do codigo para tras (e la que o ligador a poe).
 * O jogo pode estar parado na porta: no maximo SAL_ESPERA_MS somando todos os programas. */
#define SAL_ESPERA_MS 1500
/* Quanto codigo o programa tem: ele comeca na base, e as vagas moram nos dados, que vem depois. O campo de tamanho da
 * lista do kernel nao serve (no 13.60 traz um ponteiro). */
static uint64_t tamanho_do_codigo(pid_t pid, uint64_t base, uint64_t limite)
{
#define CODIGO(x) (kernel_get_vmem_protection(pid, (intptr_t)(x), CAR_PAGINA) > 0 && \
                   kernel_get_vmem_protection(pid, (intptr_t)(x), CAR_PAGINA) & PROT_EXEC)
    uint64_t a = 0, b = (limite - base) / CAR_PAGINA;
    if (limite <= base || !CODIGO(base))
        return 0;
    while (b - a > 1) {              /* a pagina a tem codigo, a b nao */
        const uint64_t m = a + (b - a) / 2;
        if (CODIGO(base + m * CAR_PAGINA))
            a = m;
        else
            b = m;
    }
#undef CODIGO
    return (a + 1) * CAR_PAGINA;
}

static uint64_t tabela_de_saltos(pid_t pid, uint64_t base)
{
    int q = 0;
    while (q < s_t.nsalta && s_t.salta[q].base != base)
        q++;
    if (q == s_t.nsalta)
        return 0;
    if (s_t.salta[q].olhada)
        return s_t.salta[q].comeco;
    s_t.salta[q].olhada = 1;
    const uint64_t t0 = agora_ms();
    uint64_t limite = UINT64_MAX;
    size_t n = 0;
    for (size_t k = 0; k < s_t.vagas.n; k++)
        if (s_t.vagas.v[k].base == base && s_t.vagas.v[k].num >= 0) {
            if ((size_t)s_t.vagas.v[k].num >= n)
                n = (size_t)s_t.vagas.v[k].num + 1;
            if (s_t.vagas.v[k].vaga < limite)
                limite = s_t.vagas.v[k].vaga;
        }
    const uint64_t texto = n ? tamanho_do_codigo(pid, base, limite) : 0;
    uint64_t *vagas = n ? calloc(n, sizeof *vagas) : NULL, lidos = 0;
    static uint8_t b[SAL_PEDACO], visto[SAL_TAM];
    uint64_t visto_em = 0;
    uint32_t falhas = 0;
    if (!vagas || !texto || texto > 1ull << 30) {
        diga("saltos: programa em 0x%llx sem tabela para olhar (codigo 0x%llx, %zu saltos)", (unsigned long long)base,
             (unsigned long long)texto, n);
        free(vagas);
        return 0;
    }
    for (size_t k = 0; k < s_t.vagas.n; k++)
        if (s_t.vagas.v[k].base == base && s_t.vagas.v[k].num >= 0)
            vagas[s_t.vagas.v[k].num] = s_t.vagas.v[k].vaga;
    for (uint64_t fim = texto; fim && !s_t.salta[q].comeco && s_t.salta_ms + (agora_ms() - t0) < SAL_ESPERA_MS;) {
        const uint64_t tam = fim < sizeof b ? fim : sizeof b;
        fim -= tam;
        if (ler(pid, base + fim, b, (size_t)tam) == 0)
            s_t.salta[q].comeco = sal_comeco(b, (size_t)tam, base + fim, base, vagas, n);
        else
            falhas++;
        /* para o registro, se a tabela nao aparecer: um salto por uma das vagas, como ele e */
        for (size_t i = 0; !s_t.salta[q].comeco && !visto_em && i + SAL_TAM <= tam; i++)
            if (b[i] == 0xff && b[i + 1] == 0x25) {
                const uint64_t v = base + fim + i + 6 + (uint64_t)(int64_t)sal_i32(b + i + 2);
                for (size_t k = 0; k < n && !visto_em; k++)
                    if (v == vagas[k]) {
                        visto_em = base + fim + i;
                        memcpy(visto, b + i, sizeof visto);
                    }
            }
        lidos += tam;
    }
    free(vagas);
    s_t.salta_ms += (uint32_t)(agora_ms() - t0);
    diga("saltos: programa em 0x%llx, tabela %s (0x%llx), li %llu KB em %llu ms", (unsigned long long)base,
         s_t.salta[q].comeco ? "achada" : "NAO achada", (unsigned long long)s_t.salta[q].comeco, (unsigned long long)(lidos >> 10),
         (unsigned long long)(agora_ms() - t0));
    if (!s_t.salta[q].comeco) {
        char h[SAL_TAM * 3 + 1] = "nenhum";
        for (int i = 0; visto_em && i < SAL_TAM; i++)
            snprintf(h + i * 3, 4, "%02x ", visto[i]);
        diga("saltos: codigo de %llu KB, %zu vagas a partir de 0x%llx, %u pedacos ilegiveis, um salto (0x%llx): %s",
             (unsigned long long)(texto >> 10), n, (unsigned long long)limite, falhas, (unsigned long long)visto_em, h);
    }
    return s_t.salta[q].comeco;
}

/* A vaga g ja e nossa: se a copia do jogo pula esta funcao, o salto volta a passar por ela (saltos.h). */
static int endireitar(pid_t pid, const car_vaga *g, const char *nome)
{
    if (g->num < 0)
        return 0;
    const uint64_t comeco = tabela_de_saltos(pid, g->base), onde = comeco + SAL_TAM * ((uint64_t)g->num + 1);
    uint8_t p[SAL_TAM], certo[8];
    if (!comeco || ler(pid, onde, p, sizeof p) != 0 || sal_conferir(p, onde, g->vaga, (uint32_t)g->num, certo) != 1)
        return 0;
    const int rc = escrever_codigo(pid, onde, certo, sizeof certo);
    diga("saltos: a copia do jogo pula %s (%02x %02x %02x %02x %02x %02x); de volta -> %d", nome, p[0], p[1], p[2], p[3], p[4], p[5], rc);
    return rc == 0;
}

/* Uma passada: acha as funcoes verdadeiras que faltam e aponta as vagas do jogo
 * para o modulo. Pode repetir a vontade: so escreve o que mudou. */
static int passada(pid_t pid, int contar)
{
    const mod_cabecalho *c = (const mod_cabecalho *)(s_m.copia + s_m.cabecalho);
    const mod_importa *imp = car_na_copia(&s_m, c->importa);
    int faltam = 0, trocadas = 0, erros = 0, religadas = 0;
    const uint64_t t0 = agora_ms();   /* medida: o jogo fica parado na porta enquanto isto roda */
    for (uint32_t i = 0; i < c->nimporta; i++) {
        uint64_t v = 0;
        if (ler(pid, imp[i].vaga, &v, 8) != 0)
            return -1;
        if (v)
            continue;
        v = achar(pid, car_na_copia(&s_m, imp[i].lib), car_na_copia(&s_m, imp[i].nome));
        if (v)
            escrever(pid, imp[i].vaga, &v, 8);
        else {
            faltam++;
            if (contar)
                diga("ainda nao esta no jogo: %s", (char *)car_na_copia(&s_m, imp[i].nome));
        }
    }
    const uint64_t t1 = agora_ms();
    cada_biblioteca(pid, olhar, NULL);
    const uint64_t t2 = agora_ms();
    achar_irmas();
    const uint64_t t3 = agora_ms();
    if (t3 - t0 > 300)
        diga("passada: demorou %llu ms (funcoes do modulo %llu, bibliotecas %llu, irmas %llu)", (unsigned long long)(t3 - t0),
             (unsigned long long)(t1 - t0), (unsigned long long)(t2 - t1), (unsigned long long)(t3 - t2));
    for (size_t k = 0; k < s_t.vagas.n; k++) {
        const car_vaga *g = s_t.vagas.v + k;
        const mod_troca *t = car_troca(&s_m, g->nid);
        uint64_t atual = 0, quer;
        if (!t && !e_de_vr(g->nid))
            continue;
        if (s_opcoes & MOD_OP_SEM_VR) {
            const char *n = t ? car_na_copia(&s_m, t->nome) : "sceHmd2";
            if (strstr(n, "Hmd2") || strstr(n, "VrTracker2") || strstr(n, "VrController") || strstr(n, "VrSetup") || strstr(n, "Sysmodule"))
                continue;
        }
        if (t && !(s_opcoes & MOD_OP_POUPA) && so_poupa(car_na_copia(&s_m, t->nome)))
            continue;
        if (s_opcoes & MOD_OP_SEM_SOM && t && strstr(car_na_copia(&s_m, t->nome), "sceAudioOut"))
            continue;
        if (ler(pid, g->vaga, &atual, 8) != 0) {
            erros++;
            continue;
        }
        if (atual >= s_m.base && atual < s_m.base + s_m.tam)
            continue;                /* ja e nossa */
        if (t && t->real) {          /* so troca quando sabe chamar a verdadeira */
            uint64_t r = 0;
            ler(pid, t->real, &r, 8);
            if (!r && !car_ligada(atual))
                continue;
            if (!r)
                escrever(pid, t->real, &atual, 8);
        }
        quer = t ? t->funcao : vazia(pid, g->nid);
        if (!quer || escrever(pid, g->vaga, &quer, 8) != 0) {
            erros++;
            continue;
        }
        if (t && !strcmp(car_na_copia(&s_m, t->nome), "sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign")) {
            const uint32_t sim = 1;
            escrever(pid, c->conversa + offsetof(mod_conversa, tem_espelho), &sim, 4);
        }
        trocadas++;
        religadas += endireitar(pid, g, t ? (char *)car_na_copia(&s_m, t->nome) : g->nid);
        diga("troca: %s em 0x%llx", t ? (char *)car_na_copia(&s_m, t->nome) : g->nid, (unsigned long long)g->vaga);
    }
    if (contar && s_opcoes & MOD_OP_POUPA)
        dizer_sons();
    if (contar || trocadas || erros)
        diga("passada: %d trocadas, %d erros, %d funcoes ainda por chegar", trocadas, erros, faltam);
    if (religadas)
        diga("saltos: %d funcoes que a copia do jogo pulava foram religadas", religadas);
    return trocadas;
}

/* -- entrar no jogo --------------------------------------------------------------- */
/* Chama f() na linha parada do jogo: pilha nova, volta para o endereco 0, que falha
 * e nos devolve o controle; depois tudo volta ao lugar. */
static long chamar(pid_t pid, uint64_t f)
{
    struct reg era, r;
    if (pt_getregs(pid, &era) != 0)
        return -1;
    r = era;
    const uint64_t sp = (((uint64_t)era.r_rsp - 1024) & ~0xfull) - 8, zero = 0;
    if (escrever(pid, sp, &zero, 8) != 0)
        return -1;
    r.r_rsp = (int64_t)sp;
    r.r_rip = (int64_t)f;
    if (pt_setregs(pid, &r) != 0)
        return -1;
    long ret = -1;
    for (int i = 0; i < 20; i++) {
        if (pt_continue(pid, 0) != 0)
            break;
        int st = 0, ms = 0;
        while (waitpid(pid, &st, WNOHANG) != pid && ms < 3000) {
            usleep(1000);
            ms++;
        }
        if (ms >= 3000) {
            diga("chamar: sem resposta em 3 s");
            kill(pid, SIGSTOP);
            waitpid(pid, &st, 0);
            break;
        }
        if (!WIFSTOPPED(st))
            return -2;
        if (pt_getregs(pid, &r) != 0)
            break;
        if (r.r_rip == 0) {
            ret = 0;
            break;
        }
        diga("chamar: sinal %d em 0x%llx", WSTOPSIG(st), (unsigned long long)r.r_rip);
        if (WSTOPSIG(st) == SIGSEGV || WSTOPSIG(st) == SIGILL || WSTOPSIG(st) == SIGBUS)
            break;
    }
    pt_setregs(pid, &era);
    return ret;
}

/* Pela porta: a linha do jogo esta parada nela e chama por nos. 0 = ainda nao ha porta. */
static uint64_t s_caixa;
static int pedir(pid_t pid, uint64_t f, const uint64_t a[6], uint64_t *rc)
{
    porta_caixa c = {.funcao = f};
    if (a)
        memcpy(c.arg, a, sizeof c.arg);
    if (escrever(pid, s_caixa + offsetof(porta_caixa, arg), c.arg, sizeof c.arg) != 0 ||
        escrever(pid, s_caixa + offsetof(porta_caixa, funcao), &c.funcao, 8) != 0)
        return -1;
    const uint64_t de = agora_ms();
    while (agora_ms() - de < 5000) {
        if (ler(pid, s_caixa, &c, sizeof c) != 0)
            return -1;
        if (!c.funcao) {
            if (rc)
                *rc = c.rc;
            return 0;
        }
        usleep(200);
    }
    diga("porta: sem resposta em 5 s");
    return -1;
}

static int achar_eboot(const biblioteca *b, void *x);
/* A abertura do Horizon (modulo/abertura.h), com o jogo ainda parado na porta: o motor le a tabela ao subir. */
static void abertura(pid_t pid)
{
    const mod_cabecalho *c = (const mod_cabecalho *)(s_m.copia + s_m.cabecalho);
    uint64_t base = 0, linha[2] = {0}, depois = 0;
    char nome[16] = {0};
    if (cada_biblioteca(pid, achar_eboot, &base) != 1 || !base || ler(pid, base + ABE_TABELA, linha, sizeof linha) != 0 ||
        linha[0] != base + ABE_NOME || ler(pid, linha[0], nome, 15) != 0 || !abertura_confere(base, linha, nome))
        return;
    const int rc = escrever(pid, c->abertura_real, &linha[1], 8) | escrever(pid, base + ABE_TABELA + 8, &c->abertura, 8);
    ler(pid, base + ABE_TABELA + 8, &depois, 8);
    diga("abertura: logos do Horizon %s (retorno %d)", depois == c->abertura ? "ligados" : "NAO ligados", rc);
}

static int colocar(pid_t pid)
{
    const size_t tam = car_tamanho(modulo_elf);
    intptr_t base = -1;
    if (s_caixa) {
        const uint64_t f = achar(pid, "libkernel.sprx", "mmap");
        const uint64_t a[6] = {0, tam, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE, (uint64_t)-1, 0};
        if (!f || pedir(pid, f, a, (uint64_t *)&base) != 0)
            base = -1;
    } else
        base = pt_mmap(pid, 0, tam, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
    if (base == 0 || base == -1) {
        diga("colocar: mmap falhou");
        return -1;
    }
    const char *erro = car_preparar(modulo_elf, (uint64_t)base, &s_m);
    if (erro) {
        diga("colocar: %s", erro);
        return -1;
    }
    mod_cabecalho *c = (mod_cabecalho *)(s_m.copia + s_m.cabecalho);
    c->pc_ip = s_pc;
    c->opcoes = s_opcoes;
    if ((s_caixa ? escrever(pid, (uint64_t)base, s_m.copia, s_m.tam) : pt_copyin(pid, s_m.copia, base, s_m.tam)) != 0) {
        diga("colocar: copia falhou");
        return -1;
    }
    /* de tras para a frente nao importa: cada parte ganha a sua permissao */
    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)modulo_elf;
    for (int i = 0; i < eh->e_phnum; i++) {
        const Elf64_Phdr *p = car_ph(modulo_elf, i);
        if (p->p_type != PT_LOAD || !p->p_memsz)
            continue;
        const uint64_t a = (uint64_t)base + (p->p_vaddr & ~(CAR_PAGINA - 1));
        const uint64_t f = ((uint64_t)base + p->p_vaddr + p->p_memsz + CAR_PAGINA - 1) & ~(CAR_PAGINA - 1);
        const int prot = (p->p_flags & PF_R ? PROT_READ : 0) | (p->p_flags & PF_W ? PROT_WRITE : 0) |
                         (p->p_flags & PF_X ? PROT_EXEC : 0);
        /* kernel_mprotect muda o bloco inteiro da memoria: o mprotect do proprio jogo tem que
         * separar cada parte antes, senao a ultima permissao vale para todas */
        int rc = 0;
        if (s_caixa) {
            const uint64_t mp = achar(pid, "libkernel.sprx", "mprotect");
            const uint64_t q[6] = {a, f - a, (uint64_t)(prot & ~PROT_EXEC)};
            uint64_t v = 0;
            rc = !mp || pedir(pid, mp, q, &v) != 0 || (int)v != 0;
        } else if (!(p->p_flags & PF_X))
            rc = pt_mprotect(pid, (intptr_t)a, f - a, prot);
        if (rc == 0 && p->p_flags & PF_X)
            rc = kernel_mprotect(pid, (intptr_t)a, f - a, prot);
        if (rc == 0 && s_caixa) {
            const int ficou = kernel_get_vmem_protection(pid, (intptr_t)a, CAR_PAGINA);
            diga("colocar: parte 0x%llx +0x%llx permissao %d (pedida %d)", (unsigned long long)a, (unsigned long long)(f - a), ficou, prot);
        }
        if (rc != 0) {
            diga("colocar: permissao 0x%x em 0x%llx falhou", (unsigned)prot, (unsigned long long)a);
            return -1;
        }
    }
    diga("colocar: %zu KiB em 0x%llx", s_m.tam >> 10, (unsigned long long)base);
    if (s_caixa && !(kernel_get_vmem_protection(pid, (intptr_t)(c->iniciar & ~(CAR_PAGINA - 1)), CAR_PAGINA) & PROT_EXEC)) {
        diga("colocar: o codigo do modulo ficou sem permissao");
        return -1;
    }
    /* as funcoes do kernel primeiro: o comeco do modulo usa elas */
    const mod_importa *imp = car_na_copia(&s_m, c->importa);
    for (uint32_t i = 0; i < c->nimporta; i++) {
        if (strcmp(car_na_copia(&s_m, imp[i].lib), "libkernel.sprx"))
            continue;
        const char *nome = car_na_copia(&s_m, imp[i].nome);
        const uint64_t v = achar(pid, "libkernel.sprx", nome);
        if (!v && !strcmp(nome, "sigaction")) {
            diga("colocar: sem sigaction, as quedas nao serao anotadas");
            continue;
        }
        if (!v || escrever(pid, imp[i].vaga, &v, 8) != 0) {
            diga("colocar: libkernel sem %s", nome);
            return -1;
        }
    }
    const long r = s_caixa ? pedir(pid, c->iniciar, NULL, NULL) : chamar(pid, c->iniciar);
    diga("colocar: comeco do modulo -> %ld", r);
    if (r != 0)
        return -1;
    if (s_opcoes & MOD_OP_SEM_TROCAS) {
        cada_biblioteca(pid, olhar, NULL);
        return 0;
    }
    if (passada(pid, 1) < 0 || !s_t.eboot)
        return -1;
    if (s_caixa)
        abertura(pid);
    return 0;
}

/* Espera a primeira instrucao do jogo e entra ali. 0 = dentro, -1 = nao deu, o jogo segue sem nos. */
static int entrar(pid_t pid)
{
    int st = 0, preso = 0;
    uint64_t entrada = 0;
    const uint64_t de = agora_ms();
    for (;;) {                       /* o jogo acabou de nascer: insiste ate ter o programa na memoria */
        if (agora_ms() - de > 5000 || kill(pid, 0) != 0)
            return -1;
        const int a = pt_attach_timed(pid, 300, &st);
        if (a == -3)
            return -1;
        if (a == -2) {
            pt_detach(pid, 0);
            if (++preso > 10)
                return -1;
        }
        if (a == 0) {
            entrada = (uint64_t)kernel_dynlib_entry_addr(pid, 0);
            uint8_t b;
            if (entrada && ler(pid, entrada, &b, 1) == 0)
                break;
            pt_detach(pid, 0);
        }
        usleep(3000);
    }
    uint8_t era = 0;
    if (ler(pid, entrada, &era, 1) != 0 || escrever_codigo(pid, entrada, &(uint8_t){0xcc}, 1) != 0) {
        diga("entrar: nao deu para parar na entrada 0x%llx", (unsigned long long)entrada);
        pt_detach(pid, 0);
        return -1;
    }
    diga("entrar: esperando a entrada 0x%llx (%llu ms depois de achar o jogo)", (unsigned long long)entrada,
         (unsigned long long)(agora_ms() - de));
    int sinal = 0, chegou = 0;
    const uint64_t inicio = agora_ms();
    while (!chegou) {
        pt_tid = 0;
        if (pt_continue(pid, sinal) != 0)
            break;
        pid_t w;
        while ((w = waitpid(pid, &st, WNOHANG)) == 0 && agora_ms() - inicio < ESPERA_ENTRADA_MS)
            usleep(200);
        if (w == 0) {                /* ja tinha passado: o residente precisa estar ligado antes do jogo */
            kill(pid, SIGSTOP);
            waitpid(pid, &st, 0);
            break;
        }
        if (w != pid || !WIFSTOPPED(st)) {
            diga("entrar: o jogo terminou (0x%x)", (unsigned)st);
            return -1;
        }
        sinal = WSTOPSIG(st);
        pt_tid = pt_event_lwp(pid);
        struct reg r;
        if (sinal == SIGTRAP && pt_tid > 0 && pt_getregs(pid, &r) == 0 && (uint64_t)r.r_rip == entrada + 1) {
            r.r_rip = (int64_t)entrada;
            chegou = pt_setregs(pid, &r) == 0;
        }
        if (sinal == SIGTRAP || sinal == SIGSTOP)
            sinal = 0;
    }
    const int limpo = escrever_codigo(pid, entrada, &era, 1);
    if (limpo != 0)
        diga("entrar: ATENCAO, a entrada nao voltou ao normal");
    int rc = -1;
    if (chegou && limpo == 0)
        rc = s_opcoes & MOD_OP_SO_ENTRADA ? 1 : colocar(pid);
    else
        diga("entrar: a entrada nao passou");
    pt_tid = 0;
    pt_detach(pid, 0);
    return rc;
}

/* Uma pagina do jogo em que ele possa escrever: a ultima dos dados do programa principal. */
static uint64_t pagina_de_dados(pid_t pid)
{
    uint64_t a = 0;
    for (size_t i = 0; i < s_t.vagas.n; i++)
        if (s_t.vagas.v[i].vaga > a)
            a = s_t.vagas.v[i].vaga;
    a &= ~(CAR_PAGINA - 1);
#define DADOS(x) ((kernel_get_vmem_protection(pid, (intptr_t)(x), CAR_PAGINA) & 7) == (PROT_READ | PROT_WRITE))
    int i = 0;
    while (i < 512 && !DADOS(a + CAR_PAGINA))     /* as ligacoes podem virar so leitura; os dados vem depois */
        a += CAR_PAGINA, i++;
    if (!s_t.vagas.n || i == 512)
        return 0;
    a += CAR_PAGINA;
    uint64_t passo = CAR_PAGINA;
    while (passo < (1u << 30) && DADOS(a + passo))
        passo *= 2;
    for (uint64_t p = passo / 2; p >= CAR_PAGINA; p /= 2)
        if (DADOS(a + p))
            a += p;
#undef DADOS
    return a;
}

/* Entra sem ptrace (porta.h). */
static int entrar_pela_porta(pid_t pid)
{
    const uint64_t de = agora_ms();
    uint64_t entrada = 0, pag = 0;
    uint8_t b;
    s_caixa = 0;
    while (!pag) {
        if (agora_ms() - de > 5000 || kill(pid, 0) != 0) {
            diga("porta: o jogo nao ficou pronto (entrada 0x%llx, %zu ligacoes)", (unsigned long long)entrada, s_t.vagas.n);
            return -1;
        }
        entrada = (uint64_t)kernel_dynlib_entry_addr(pid, 0);
        if (entrada && ler(pid, entrada, &b, 1) == 0) {
            cada_biblioteca(pid, olhar, NULL);
            pag = s_t.eboot ? pagina_de_dados(pid) : 0;
        }
        if (!pag) {
            esquecer();
            usleep(2000);
        }
    }
    esquecer();
    const uint64_t caixa = pag + CAR_PAGINA - 256;
    uint8_t era[512], nosso[512];
    const size_t n = porta_codigo(nosso, caixa);
    if (ler(pid, entrada, era, n) != 0 || escrever_codigo(pid, entrada, nosso, n) != 0) {
        escrever_codigo(pid, entrada, era, n);
        diga("porta: nao deu para escrever em 0x%llx", (unsigned long long)entrada);
        return -1;
    }
    diga("porta: esperando em 0x%llx, caixa 0x%llx (%llu ms depois de achar o jogo)", (unsigned long long)entrada,
         (unsigned long long)caixa, (unsigned long long)(agora_ms() - de));
    porta_caixa c = {0}, antes;
    uint64_t pilha[8];
    while (ler(pid, caixa, &c, sizeof c) != 0 || c.chegou != PORTA_AQUI) {
        if (kill(pid, 0) != 0) {
            diga("porta: o jogo terminou");
            return -1;
        }
        if (agora_ms() - de > ESPERA_ENTRADA_MS) {
            escrever_codigo(pid, entrada, era, n);
            diga("porta: o jogo nao passou por ela");
            return -1;
        }
        usleep(500);
    }
    const uint64_t chegou = agora_ms();
    if (ler(pid, c.rc, pilha, sizeof pilha) != 0) {
        diga("porta: pilha 0x%llx ilegivel", (unsigned long long)c.rc);
        return -1;
    }
    porta_antes(&c, pilha, &antes);
    s_caixa = caixa;
    const int rc = colocar(pid);
    const mod_cabecalho *cab = s_m.copia ? (const mod_cabecalho *)(s_m.copia + s_m.cabecalho) : NULL;
    const uint64_t volta[6] = {c.pilha};
    const uint32_t um = 1;
    /* daqui para baixo tudo precisa dar certo, senao o jogo fica parado na porta */
    const uint64_t f = cab ? cab->retomar : 0;
    s_caixa = 0;
    if (!f || escrever(pid, caixa + offsetof(porta_caixa, arg), volta, sizeof volta) != 0 ||
        escrever(pid, caixa + offsetof(porta_caixa, funcao), &f, 8) != 0) {
        diga("porta: o jogo ficou preso; feche e abra de novo");
        return -1;
    }
    usleep(5000);                    /* ja esta no modulo, longe do codigo que vai voltar */
    const int limpo = escrever_codigo(pid, entrada, era, n) | escrever(pid, caixa, &antes, sizeof antes);
    if (limpo != 0)
        diga("porta: ATENCAO, o comeco do jogo nao voltou ao normal");
    escrever(pid, cab->livre, &um, sizeof um);
    diga("porta: o jogo esperou %llu ms e seguiu", (unsigned long long)(agora_ms() - chegou));
    return rc;
}

/* -- com o jogo aberto --------------------------------------------------------------- */
static void passar_log(pid_t pid, uint64_t *lido)
{
    const mod_cabecalho *c = (const mod_cabecalho *)(s_m.copia + s_m.cabecalho);
    static char b[MOD_LOG + 1];
    uint64_t w = 0;
    if (ler(pid, c->conversa, &w, 8) != 0 || w <= *lido || w - *lido > 1u << 30)   /* ao fechar vem lixo */
        return;
    if (w - *lido > MOD_LOG)
        *lido = w - MOD_LOG;
    const uint64_t log = c->conversa + offsetof(mod_conversa, log), i = *lido % MOD_LOG, n = w - *lido;
    const uint64_t a = n < MOD_LOG - i ? n : MOD_LOG - i;
    if (ler(pid, log + i, b, a) != 0 || (n > a && ler(pid, log, b + a, n - a) != 0))
        return;
    b[n] = 0;
    if (strstr(b, "falta no jogo: "))
        s_falta_arquivo = 1;
    if (s_log) {
        fwrite(b, 1, n, s_log);
        fflush(s_log);
    }
    *lido = w;
}

/* O raio-X: onde cada linha do jogo esta parada. Para o jogo por um instante. */
static struct { biblioteca b[160]; ligacao l[160]; uint8_t lida[160]; int n; } s_f;
static int juntar(const biblioteca *b, void *x)
{
    (void)x;
    if (s_f.n < 160)
        s_f.b[s_f.n++] = *b;
    return 0;
}
/* -1 = nenhuma. O tamanho que o kernel guarda nao serve: vale a base mais perto, abaixo. */
static int de_quem(uint64_t a)
{
    int q = -1;
    for (int i = 0; i < s_f.n; i++)
        if (s_f.b[i].base && a >= s_f.b[i].base && a - s_f.b[i].base < 0x8000000 && (q < 0 || s_f.b[i].base > s_f.b[q].base))
            q = i;
    return q;
}
static void onde(uint64_t a, char *o, size_t n)
{
    const int q = de_quem(a);
    snprintf(o, n, "?");
    if (a >= s_m.base && a < s_m.base + s_m.tam)
        snprintf(o, n, "FANTASMA+0x%llx", (unsigned long long)(a - s_m.base));
    else if (q >= 0) {
        const biblioteca *b = s_f.b + q;
        const char *nome = strrchr(b->caminho, '/');
        const uint64_t d = a - b->base;
        if (!s_f.lida[q]) {
            s_f.lida[q] = 1;
            ler_ligacao(b->secoes, &s_f.l[q]);
        }
        const ligacao *l = &s_f.l[q];
        uint64_t melhor = 0;
        char nid[12] = "";
        for (size_t k = 1; b->handle && l->sym && l->str && (k + 1) * sizeof(Elf64_Sym) <= l->tsym; k++) {
            const Elf64_Sym *y = (const Elf64_Sym *)l->sym + k;
            if (y->st_value > melhor && y->st_value <= d && y->st_shndx && y->st_name + 12 <= l->tstr) {
                melhor = y->st_value;
                memcpy(nid, l->str + y->st_name, 11);
            }
        }
        snprintf(o, n, "%s+0x%llx (%s+0x%llx)", nome ? nome + 1 : b->caminho, (unsigned long long)d, nid, (unsigned long long)(d - melhor));
    }
}
/* `a` e o endereco de volta de uma chamada? Diz qual. 0 = nao e. */
static int chamada(pid_t pid, uint64_t a, char *o, size_t n)
{
    uint8_t c[7], p[6];
    int32_t d;
    uint64_t vaga = 0, alvo = 0;
    if (a < 0x10000 || (de_quem(a) < 0 && !(a >= s_m.base && a < s_m.base + s_m.tam)) || ler(pid, a - 7, c, 7) != 0)
        return 0;
    if (c[2] == 0xe8) {
        memcpy(&d, c + 3, 4);
        alvo = a + (uint64_t)(int64_t)d;
        if (ler(pid, alvo, p, 6) != 0)
            return 0;
        if (p[0] == 0xff && p[1] == 0x25) {
            memcpy(&d, p + 2, 4);
            vaga = alvo + 6 + (uint64_t)(int64_t)d;
        }
    } else if (c[1] == 0xff && c[2] == 0x15) {
        memcpy(&d, c + 3, 4);
        vaga = a + (uint64_t)(int64_t)d;
    } else if (!((c[5] == 0xff && (c[6] & 0xf8) == 0xd0) || (c[4] == 0xff && (c[5] & 0xf8) == 0x50) || (c[4] == 0x41 && c[5] == 0xff) ||
                 (c[1] == 0xff && (c[2] & 0xf8) == 0x90)))
        return 0;
    o[0] = 0;
    for (size_t i = 0; vaga && i < s_t.vagas.n; i++)
        if (s_t.vagas.v[i].vaga == vaga)
            snprintf(o, n, "-> %s", s_t.vagas.v[i].nid);
    if (!o[0] && alvo)
        snprintf(o, n, "-> 0x%llx", (unsigned long long)alvo);
    return 1;
}
/* Para onde vao as leituras rapidas (APR) do jogo: so le, nao para nem muda nada. */
static void espiar(pid_t pid);
static void leituras(pid_t pid)
{
    static const char k[][2][12] = {
        {"rqwFKI4PAiM", "Wait"}, {"eE4Szl8sil8", "Submit"}, {"qvMUCyyaCSI", "SubmitId"}, {"ASoW5WE-UPo", "SubmitRes"},
        {"WT-5NKy42fw", "Ids"}, {"gEpBkcwxUjw", "IdsTam"}, {"QzB4O+bJQyA", "IdsTamCada"}, {"eYAh2vlCY-U", "IdsCada"},
        {"i3HWvW35jao", "PreIds"}, {"w5fcCG+t31g", "PreIdsTam"}, {"C+Khtbbx2g8", "PreIdsTamC"}, {"VB-BtuIW8Xc", "PreIdsCada"},
        {"WvEu7yl3Ivg", "Tamanho"}, {"ApkYaHb8Sek", "Estado"}, {"x-v44qRnzVA", "Ctrl"}};
    memset(&s_f, 0, sizeof s_f);
    cada_biblioteca(pid, olhar, NULL);
    cada_biblioteca(pid, juntar, NULL);
    for (int i = 0; i < s_f.n; i++)
        if (strstr(s_f.b[i].caminho, "Ampr") || strstr(s_f.b[i].caminho, "PlayGo") || strstr(s_f.b[i].caminho, "libkernel"))
            diga("leitura: %s em 0x%llx", s_f.b[i].caminho, (unsigned long long)s_f.b[i].base);
    int no_ampr = 0;
    for (size_t i = 0; i < s_t.vagas.n; i++) {
        const car_vaga *g = s_t.vagas.v + i;
        uint64_t v = 0, b = 0;
        if (ler(pid, g->vaga, &v, 8) != 0)
            continue;
        const int q = de_quem(v);
        no_ampr += q >= 0 && strstr(s_f.b[q].caminho, "Ampr") != NULL;
        for (size_t n = 0; n < sizeof k / sizeof k[0]; n++)
            if (!strcmp(k[n][0], g->nid)) {
                char x[300];
                onde(v, x, sizeof x);
                ler(pid, v, &b, 8);
                diga("leitura: %s -> 0x%llx %s, comeca com %016llx", k[n][1], (unsigned long long)v, x, (unsigned long long)b);
            }
    }
    diga("leitura: %d funcoes ligadas ao libSceAmpr", no_ampr);
    for (int i = 0; i < s_f.n; i++)
        soltar(&s_f.l[i]);
}

/* O teste por partes: cada abertura do jogo liga uma parte nossa, e o resultado escolhe a proxima. */
static int s_etapa, s_fim;
static const uint32_t k_etapas[] = {MOD_OP_SEM_TROCAS, MOD_OP_SEM_VR, MOD_OP_VR_RECUSA, MOD_OP_SO_ENTRADA, 0};
static void veredito(pid_t pid)
{
    if (!(s_opcoes & MOD_OP_SOZINHO) || s_fim)
        return;
    cada_biblioteca(pid, olhar, NULL);
    const int ok = s_t.menu;
    diga("TESTE %d (chave %u): %s", s_etapa + 1, k_etapas[s_etapa], ok ? "passou" : "travou");
    const int de = s_etapa;
    if (de == 0)
        s_etapa = ok ? 1 : 3;
    else if (de == 1 && ok)
        s_etapa = 2;
    else if (de == 2 && ok)
        s_etapa = 4;                 /* o normal, agora com as leituras anotadas */
    else
        s_fim = 1;
    if (s_fim)
        aviso("NexoVR: teste %d %s. Acabou, pode fechar", de + 1, ok ? "passou" : "travou");
    else
        aviso("NexoVR: teste %d %s. Feche e abra o jogo de novo", de + 1, ok ? "passou" : "travou");
}

/* O jogo como ele e, para comparar. */
static void so_olhar(pid_t pid, intptr_t proc)
{
    diga("so olhar");
    if (s_opcoes & MOD_OP_SOZINHO && !s_fim)
        aviso("NexoVR: teste %d comecou, espere o aviso", s_etapa + 1);
    for (unsigned i = 0; kill(pid, 0) == 0 && kernel_get_proc(pid) == proc && !existe(SAIR); i++) {
        if (i == 5 || i == 50 || i == 200)
            leituras(pid);
        if (i == 200)
            veredito(pid);
        usleep(100000);
    }
    diga("o jogo fechou");
}

static void fotografar(pid_t pid)
{
    static uint64_t pilha[64][1024];
    static struct reg r[64];
    static int tem[64];
    lwpid_t t[64];
    int st = 0;
    memset(&s_f, 0, sizeof s_f);
    cada_biblioteca(pid, juntar, NULL);
    const uint64_t de = agora_ms();
    const int a = pt_attach_timed(pid, 1000, &st);
    if (a != 0) {
        diga("raio-X: nao deu (%d)", a);
        if (a == -2)
            pt_detach(pid, 0);
        return;
    }
    const int n = pt_lwps(pid, t, 64);
    for (int i = 0; i < n; i++) {
        pt_tid = t[i];
        memset(&r[i], 0, sizeof r[i]);
        pt_getregs(pid, &r[i]);
        pt_tid = 0;
        for (tem[i] = sizeof pilha[0]; tem[i] >= 256 && pt_copyout(pid, r[i].r_rsp, pilha[i], (size_t)tem[i]) != 0;)
            tem[i] /= 2;
    }
    pt_detach(pid, WSTOPSIG(st) == SIGSTOP ? 0 : WSTOPSIG(st));
    diga("raio-X: %d linhas, jogo parado por %llu ms", n, (unsigned long long)(agora_ms() - de));
    for (int i = 0; i < n; i++) {
        char x[300], y[64];
        onde((uint64_t)r[i].r_rip, x, sizeof x);
        diga("linha %d: %s rax 0x%llx rdi 0x%llx rsi 0x%llx rdx 0x%llx, pilha %d", t[i], x, (unsigned long long)r[i].r_rax,
             (unsigned long long)r[i].r_rdi, (unsigned long long)r[i].r_rsi, (unsigned long long)r[i].r_rdx, tem[i]);
        for (int k = 0, ditas = 0; tem[i] >= 256 && k < tem[i] / 8 && ditas < 24; k++)
            if (chamada(pid, pilha[i][k], y, sizeof y)) {
                onde(pilha[i][k], x, sizeof x);
                diga("    %s %s", x, y);
                ditas++;
            }
    }
    espiar(pid);                     /* com o jogo aberto: os pedacos de memoria pedidos em espiar.txt */
    for (int i = 0; i < s_f.n; i++)
        soltar(&s_f.l[i]);
}

/* Pedacos da memoria do jogo que queremos ver quando ele quebra, para descobrir a causa sem outro teste.
 * Cada linha de espiar.txt: biblioteca, deslocamento (hex), quantos ponteiros seguir (cada um com o
 * deslocamento depois de seguir), "=", tamanho em bytes. Ex.: "psvr2.prx 36640 0 = 40". */
static void espiar(pid_t pid)
{
    FILE *f = fopen(PASTA "/espiar.txt", "r");
    char l[200];
    for (int quantas = 0; f && quantas < 40 && fgets(l, sizeof l, f); quantas++) {
        char *p = l, nome[80];
        int usado = 0;
        if (l[0] == '#' || sscanf(l, "%79s%n", nome, &usado) != 1)
            continue;
        p += usado;
        uint64_t a = 0;
        for (int i = 0; i < s_f.n; i++) {
            const char *b = strrchr(s_f.b[i].caminho, '/');
            if (!strcmp(b ? b + 1 : s_f.b[i].caminho, nome))
                a = s_f.b[i].base;
        }
        int ok = a != 0;
        a += strtoull(p, &p, 16);
        for (;;) {
            while (*p == ' ')
                p++;
            if (!*p || *p == '=' || *p == '\n' || *p == '\r')
                break;
            char *q;
            const uint64_t d = strtoull(p, &q, 16);
            if (q == p)
                break;
            p = q;
            uint64_t v = 0;
            ok = ok && ler(pid, a, &v, 8) == 0 && v > 0x10000;
            a = v + d;
        }
        size_t tam = *p == '=' ? (size_t)strtoull(p + 1, NULL, 16) : 8;
        uint8_t v[256];
        if (tam > sizeof v)
            tam = sizeof v;
        l[strcspn(l, "\r\n")] = 0;
        if (!ok || ler(pid, a, v, tam) != 0) {
            diga("espiar %s: nao deu para ler (0x%llx)", l, (unsigned long long)a);
            continue;
        }
        diga("espiar %s: em 0x%llx", l, (unsigned long long)a);
        for (size_t i = 0; i < tam; i += 32) {
            char h[110];
            int n = 0;
            for (size_t k = i; k < i + 32 && k < tam; k++)
                n += snprintf(h + n, sizeof h - (size_t)n, "%02x%s", v[k], k % 8 == 7 ? " " : "");
            h[n++] = '|';
            for (size_t k = i; k < i + 32 && k < tam; k++)
                h[n++] = v[k] >= 32 && v[k] < 127 ? (char)v[k] : '.';
            h[n] = 0;
            diga("    +%02zx %s", i, h);
        }
    }
    if (f)
        fclose(f);
}

/* Alguns jogos cuidam do proprio erro e seguem (FNAF: Help Wanted, Walking Dead): o aviso na TV espera o jogo fechar. */
#define QUEDA_RECENTE 60000
#define PARADA_RECENTE 5000                  /* o sinal 5 so conta como queda se o jogo fechar logo em seguida */
static uint64_t s_quebrou_prazo;
static uint64_t s_quebrou_ms;
/* O jogo quebrou e o modulo segura a linha (ate 4 s) para anotarmos onde foi. So le: sem ptrace. */
static void queda(pid_t pid, const mod_cabecalho *c)
{
    static uint64_t pilha[2048];
    static const char *const k[] = {"", "rdi", "rsi", "rdx", "rcx", "r8", "r9", "rax", "rbx", "rbp", "r10", "r11", "r12", "r13", "r14", "r15"};
    struct { uint32_t queda, sinal; uint64_t end, r[25]; } q;
    _Static_assert(sizeof q == offsetof(mod_conversa, vazia) - offsetof(mod_conversa, queda), "a queda");
    char x[300], y[64];
    if (ler(pid, c->conversa + offsetof(mod_conversa, queda), &q, sizeof q) != 0)
        return;
    memset(&s_f, 0, sizeof s_f);
    cada_biblioteca(pid, juntar, NULL);
    onde(q.r[20], x, sizeof x);
    diga("%s: sinal %u, endereco 0x%llx, em 0x%llx %s", q.sinal == 5 ? "PARADA (o jogo costuma seguir)" : "QUEDA", q.sinal, (unsigned long long)q.end, (unsigned long long)q.r[20], x);
    for (int i = 1; i < 16; i++) {
        onde(q.r[i], x, sizeof x);
        diga("    %s 0x%llx %s", k[i], (unsigned long long)q.r[i], x[0] == '?' ? "" : x);
    }
    uint8_t v[48];
    if (q.r[20] > 0x10000 && ler(pid, q.r[20] - 24, v, sizeof v) == 0) {
        char h[3 * sizeof v + 1];
        for (size_t i = 0; i < sizeof v; i++)
            snprintf(h + 3 * i, 4, "%02x ", v[i]);
        diga("    codigo (a queda e no 25o): %s", h);
    }
    size_t tem = sizeof pilha;
    while (tem >= 256 && ler(pid, q.r[23], pilha, tem) != 0)
        tem /= 2;
    for (size_t i = 0, ditas = 0; tem >= 256 && i < tem / 8 && ditas < 40; i++)
        if (chamada(pid, pilha[i], y, sizeof y)) {
            onde(pilha[i], x, sizeof x);
            diga("    pilha +0x%zx: %s %s", i * 8, x, y);
            ditas++;
        }
    espiar(pid);
    for (int i = 0; i < s_f.n; i++)
        soltar(&s_f.l[i]);
    const uint32_t dois = 2;
    escrever(pid, c->conversa + offsetof(mod_conversa, queda), &dois, 4);
    s_quebrou_ms = agora_ms();
    s_quebrou_prazo = q.sinal == 5 ? PARADA_RECENTE : QUEDA_RECENTE;
}

/* As bordas pretas do Unreal (mascara.h). Procura um pedaco por vez, para nao atrasar a conversa com o modulo, e
 * depois confere uma vez por segundo. O arquivo /data/fantasma/com_mascara deixa o jogo como ele e. */
#define COM_MASCARA PASTA "/com_mascara"
static int achar_eboot(const biblioteca *b, void *x)
{
    const char *n = strrchr(b->caminho, '/');
    if (strcmp(n ? n + 1 : b->caminho, "eboot.bin"))
        return 0;
    *(uint64_t *)x = b->base;
    return 1;
}
static void mascara(pid_t pid, unsigned i)
{
    static mas_estado m;
    static uint8_t buf[MAS_PEDACO];
    static uint64_t base, off, comecou;
    static int etapa, dita;          /* 0 procurando, 1 conferindo, 2 nada a fazer */
    if (i == 0) {
        memset(&m, 0, sizeof m);
        base = off = 0;
        etapa = dita = 0;
        if (existe(COM_MASCARA)) {
            etapa = 2;
            diga("bordas: com_mascara existe, deixo como o jogo faz");
        }
    }
    if (etapa == 0 && i >= 200 && i % 4 == 0) {
        if (!base) {
            comecou = agora_ms();
            if (cada_biblioteca(pid, achar_eboot, &base) != 1 || !base) {
                diga("bordas: nao achei o programa do jogo");
                etapa = 2;
                return;
            }
        }
        const int leu = off < (512ull << 20) && ler(pid, base + off, buf, sizeof buf) == 0;
        if (leu) {
            mas_olhar(&m, buf, sizeof buf, base + off);
            off += MAS_PEDACO - MAS_SOBRA;
        }
        if (!leu || m.texto) {       /* o texto vem depois do codigo: achou, ja passou por todas as consultas */
            const int n = mas_escolher(&m);
            etapa = n ? 1 : 2;
            diga("bordas: %s; li %llu MB em %llu ms, %d consultas de ajustes, %d vagas da mascara",
                 n ? "jogo em Unreal, ajuste da mascara achado" : m.texto ? "o ajuste existe, mas nao achei onde mora" : "este jogo nao tem o ajuste",
                 (unsigned long long)(off >> 20), (unsigned long long)(agora_ms() - comecou), m.ncand, n);
        }
    }
    if (etapa == 1 && i % 200 == 0)
        for (int k = 0; k < m.nvagas; k++) {
            uint64_t p = 0;
            uint32_t v[2] = {9, 9};
            const uint32_t zero[2] = {0, 0};
            if (ler(pid, m.vagas[k], &p, 8) != 0 || p < 0x10000 || p & 3 || ler(pid, p, v, 8) != 0)
                continue;
            if (v[0] > 1 || v[1] > 1) {
                if (!dita++)
                    diga("bordas: na vaga %d ha %u e %u, nao parece o ajuste; nao mexo", k, v[0], v[1]);
                continue;
            }
            if (!v[0] && !v[1])
                continue;
            const int rc = escrever(pid, p, zero, 8);
            ler(pid, p, v, 8);
            if (dita++ < 5)
                diga("bordas: mascara desligada (vaga %d, retorno %d, ficou %u e %u)", k, rc, v[0], v[1]);
        }
}

static volatile uint32_t s_ouvido;   /* o Quest que se anunciou (ouvir_quest) */
static void servir(pid_t pid, intptr_t proc)
{
    const mod_cabecalho *c = (const mod_cabecalho *)(s_m.copia + s_m.cabecalho);
    uint64_t lido = 0;
    s_quebrou_ms = 0;
    for (unsigned i = 0;; i++) {
        if (kill(pid, 0) != 0 || kernel_get_proc(pid) != proc)
            break;
        if (i % 20 == 0)
            passar_log(pid, &lido);
        if (i % 200 == 0 && s_ouvido) {          /* o Quest mudou de endereco com o jogo aberto: conta ao modulo */
            const uint64_t onde_ip = s_m.base + s_m.cabecalho + offsetof(mod_cabecalho, pc_ip);
            const uint32_t novo = s_ouvido;
            uint32_t era = 0;
            if (ler(pid, onde_ip, &era, 4) == 0 && era != novo && escrever(pid, onde_ip, &novo, 4) == 0)
                diga("achar: o jogo aberto passa a usar o endereco novo do Quest");
        }
        mascara(pid, i);
        uint32_t p[2] = {0, 0};      /* pedido, feito */
        if (ler(pid, c->conversa + offsetof(mod_conversa, pedido), p, sizeof p) != 0)
            break;
        uint32_t quebra = 0;
        if (ler(pid, c->conversa + offsetof(mod_conversa, queda), &quebra, 4) == 0 && quebra == 1) {
            passar_log(pid, &lido);
            queda(pid, c);
        }
        if (p[0] != p[1]) {
            if (!(s_opcoes & MOD_OP_SEM_TROCAS))
                passada(pid, 0);
            escrever(pid, c->conversa + offsetof(mod_conversa, feito), &p[0], 4);
        } else if (i % 400 == 399 && !(s_opcoes & MOD_OP_SEM_TROCAS))
            passada(pid, 0);
        if (i % 2000 == 1999) {      /* a cada 10 s; aos 20, se nada foi ao headset, o raio-X */
            uint32_t q[3] = {0};
            static uint32_t era[3];
            if (i < 2000)
                memset(era, 0, sizeof era);
            if (ler(pid, c->conversa + offsetof(mod_conversa, quadros_vr), q, sizeof q) == 0 &&
                (i < 24000 || q[1] == era[1]))
                diga("jogo: %u imagens ao headset, %u a TV, %u vezes perguntou do headset", q[0], q[1], q[2]);
            memcpy(era, q, sizeof era);
            if (i == 3999 && q[0] == 0) {
                leituras(pid);       /* o raio-X usa ptrace: so quando pedido */
            }
        }
        if (i == 4100)
            veredito(pid);
        if (i == 60)
            leituras(pid);
        if (i % 100 == 50 && existe(FOTO)) {
            unlink(FOTO);
            fotografar(pid);
        }
        if (i % 100 == 0 && existe(SAIR)) {
            passar_log(pid, &lido);
            return;
        }
        usleep(5000);
    }
    diga("o jogo fechou");
    if (s_quebrou_ms && agora_ms() - s_quebrou_ms < s_quebrou_prazo) {
        biblioteca_recado = s_falta_arquivo ? 1 : 2;   /* the headset says it too */
        if (s_falta_arquivo)
            aviso(FALA("FrameFive: this copy of the game is missing a file, so it can't open. Reinstall the game",
                       "FrameFive: er ontbreekt een bestand in deze game, daarom start hij niet"));
        else
            aviso(FALA("FrameFive: the game crashed. Open it again", "FrameFive: de game is gecrasht. Open hem opnieuw"));
    }
    s_falta_arquivo = 0;
    unlink(DENTRO);
}

/* Se este payload foi enviado de novo com o jogo aberto: continua com o modulo que ja esta la. */
static int adotar(pid_t pid)
{
    int p = 0;
    unsigned long long base = 0, cab = 0;
    FILE *f = fopen(DENTRO, "r");
    if (!f)
        return -1;
    const int n = fscanf(f, "%d %llx %llx", &p, &base, &cab);
    fclose(f);
    uint64_t magica = 0;
    if (n != 3 || p != pid || ler(pid, base + cab, &magica, 8) != 0 || magica != MOD_MAGICA ||
        car_preparar(modulo_elf, base, &s_m) || s_m.cabecalho != cab)
        return -1;
    diga("o modulo ja esta no jogo: continuo com ele");
    return 0;
}

/* -- achar o jogo ---------------------------------------------------------------------- */
int e_vr1(const char *id, char nome[128]);   /* biblioteca.c */
/* ha algum jogo aberto (o programa principal de um jogo se chama eboot.bin); na duvida, sim */
int jogo_aberto(void)
{
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0}, ha = 1;
    size_t n = 0;
    if (sysctl(mib, 4, NULL, &n, NULL, 0) != 0)
        return 1;
    n += 4096;
    uint8_t *b = malloc(n);
    if (b && sysctl(mib, 4, b, &n, NULL, 0) == 0) {
        ha = 0;
        for (uint8_t *p = b; p + 0x200 < b + n && *(int *)p > 0 && !ha; p += *(int *)p)
            ha = !strcmp((const char *)(p + 447), "eboot.bin");
    }
    free(b);
    return ha;
}
int vr1_desligado(void) { return existe(PASTA "/sem_vr1"); }
static struct { pid_t pid; int veredito; } s_vistos[16];     /* 0 ainda nao sei, -1 nao e, 1 tratado */
static unsigned s_vez;

static pid_t procurar(char titulo[12])
{
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0};
    size_t n = 0;
    if (sysctl(mib, 4, NULL, &n, NULL, 0) != 0)
        return -1;
    n += 4096;
    uint8_t *b = malloc(n);
    pid_t achou = -1;
    if (!b || sysctl(mib, 4, b, &n, NULL, 0) != 0)
        n = 0;
    for (uint8_t *p = b; p && p + 0x200 < b + n && achou < 0;) {
        const int passo = *(int *)p;
        const pid_t pid = *(pid_t *)(p + 72);
        const char *nome = (const char *)(p + 447);
        if (passo <= 0)
            break;
        p += passo;
        if (strcmp(nome, "eboot.bin"))
            continue;
        unsigned k = 0;
        while (k < 16 && s_vistos[k].pid != pid)
            k++;
        if (k == 16) {
            k = s_vez++ % 16;
            s_vistos[k].pid = pid;
            s_vistos[k].veredito = 0;
        }
        if (s_vistos[k].veredito)
            continue;
        uint8_t info[0x80];
        memset(info, 0, sizeof info);
        if (sceKernelGetAppInfo(pid, info) != 0 || !info[0x10])
            continue;
        uint32_t marcas;
        memcpy(&marcas, info + 0x4c, 4);
        memcpy(titulo, info + 0x10, 9);
        titulo[9] = 0;
        int serve = !strncmp(titulo, "PPSA", 4) && marcas & MARCA_VR2;
        /* Prova "e o jogo ou somos nos": o jogo anotado em quieto.txt abre sem o NexoVR, direto na TV. */
        int pedido = 0;
        if (serve) {
            FILE *fq = fopen(PASTA "/quieto.txt", "r");
            if (fq) {
                char lido[16] = "";
                if (fgets(lido, sizeof lido, fq) && !strncmp(lido, titulo, 9))
                    pedido = 1;
                fclose(fq);
            }
        }
        if (pedido)
            serve = 0;
        diga("abriu %s, pid %d, marcas 0x%x: %s", titulo, pid, marcas,
             pedido ? "anotado em quieto.txt, deixo quieto" : serve ? "e de PS VR2" : "nao e de PS VR2, deixo quieto");
        s_vistos[k].veredito = serve ? 1 : -1;
        char nome1[128];
        if (!strncmp(titulo, "CUSA", 4) && !vr1_desligado() && e_vr1(titulo, nome1)) {   /* quem entra nele e o programa de vr1/ */
            const int ligado = vr1_ligado();
            diga("%s e de PS VR1: %s", titulo, ligado ? "com o programa de PS VR1" : "o programa de PS VR1 nao esta ligado");
            if (ligado)
                aviso(FALA("FrameFive: PS VR1 support is experimental. This game may not work", "FrameFive: PS VR1 is experimenteel. Deze game werkt misschien niet"));
            else
                aviso(FALA("FrameFive: to play this PS VR1 game in VR, open it from FrameFive on your Steam Frame", "FrameFive: open deze PS VR1-game vanuit FrameFive op je Steam Frame"));
        }
        if (serve)
            achou = pid;
    }
    free(b);
    return achou;
}

/* -- onde esta o Quest -----------------------------------------------------------------
 * O app se anuncia na rede da casa a cada 2 s ("NXVR", porta PORTA_ACHAR) enquanto ninguem fala com ele. O endereco fica em
 * quest.txt, para valer depois de reiniciar o console. pc.txt, escrito a mao, continua valendo se nenhum Quest foi ouvido.
 * Com um Quest ligado, o anuncio de outro nao toma o lugar dele. */
static uint32_t ip_do_arquivo(const char *c)
{
    char t[64] = {0};
    struct in_addr a = {0};
    FILE *f = fopen(c, "r");
    if (f) {
        if (!fgets(t, sizeof t, f))
            t[0] = 0;
        fclose(f);
    }
    t[strcspn(t, " \r\n")] = 0;
    return inet_pton(AF_INET, t, &a) == 1 ? a.s_addr : 0;
}
uint32_t residente_ip_quest(void)
{
    uint32_t ip = s_ouvido;
    if (!ip)
        ip = ip_do_arquivo(PASTA "/quest.txt");
    return ip ? ip : ip_do_arquivo(PASTA "/pc.txt");
}
int biblioteca_ligada(void);
static void *ouvir_quest(void *x)
{
    (void)x;
    int fd = -1;
    for (;;) {
        if (fd < 0) {
            struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(PORTA_ACHAR), .sin_addr.s_addr = htonl(INADDR_ANY)};
            const int sim = 1;
            fd = socket(AF_INET, SOCK_DGRAM, 0);
            setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &sim, sizeof sim);
            if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof a) != 0) {
                static int dito;
                if (!dito++)
                    diga("achar: a porta %d nao abriu (%d)", PORTA_ACHAR, errno);
                if (fd >= 0)
                    close(fd);
                fd = -1;
                sleep(5);
                continue;
            }
        }
        uint8_t b[64];
        struct sockaddr_in de;
        socklen_t k = sizeof de;
        const ssize_t n = recvfrom(fd, b, sizeof b, 0, (struct sockaddr *)&de, &k);
        if (n < 0) {
            close(fd);
            fd = -1;
            sleep(1);
            continue;
        }
        if (n < 8 || memcmp(b, "NXVR", 4) || de.sin_addr.s_addr == s_ouvido || biblioteca_ligada())
            continue;
        s_ouvido = de.sin_addr.s_addr;
        char t[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &de.sin_addr, t, sizeof t);
        diga("achar: Quest em %s", t);
        FILE *f = fopen(PASTA "/quest.txt", "w");
        if (f) {
            fprintf(f, "%s\n", t);
            fclose(f);
        }
    }
    return NULL;
}

/* As gravacoes que as versoes de teste deixavam em PASTA. So estes nomes; mais nada e apagado. */
static int e_de_teste(const char *n)
{
    static const char *const como[] = {"f_###.y", "foto_#.yuv", "cam_#_m.bin", "cam_#_c.bin", "spb_#_#.bin", "spb_#_#_###.bin",
                                       "tmp_prova.log", "tmp_sw.log", "tmp_sw2.log"};
    for (unsigned i = 0; i < sizeof como / sizeof como[0]; i++) {
        const char *a = n, *b = como[i];
        while (*a && (*b == *a || (*b == '#' && *a >= '0' && *a <= '9')))
            a++, b++;
        if (!*a && !*b)
            return 1;
    }
    return 0;
}
static void limpar_testes(void)
{
    DIR *d = opendir(PASTA);
    unsigned n = 0;
    if (!d)
        return;
    for (struct dirent *x; (x = readdir(d));) {
        char c[320];
        if (!e_de_teste(x->d_name))
            continue;
        snprintf(c, sizeof c, PASTA "/%s", x->d_name);
        n += unlink(c) == 0;
    }
    closedir(d);
    if (n)
        diga("limpeza: %u gravacoes de teste apagadas", n);
}

/* pede ao residente que ja estava ligado para sair, e espera ate 5 s */
static void sair_do_antigo(const char *vivo, const char *sair)
{
    int antigo = 0;
    FILE *f = fopen(vivo, "r");
    if (!f)
        return;
    if (fscanf(f, "%d", &antigo) != 1)
        antigo = 0;
    fclose(f);
    if (antigo > 0 && antigo != getpid() && kill(antigo, 0) == 0) {
        close(open(sair, O_CREAT | O_WRONLY, 0666));
        for (int i = 0; i < 50 && existe(vivo); i++)
            usleep(100000);
    }
}

void biblioteca_preparar(void);
void biblioteca_iniciar(void);
static void ler_pc(void) { s_pc = residente_ip_quest(); }

/* A captura de video e som do PS5 (modo hardware e som do jogo) e um programa a parte, por seguranca: se ela cair, o
 * residente e o jogo seguem. Mas quem a liga e o residente: ela vem aqui dentro e vai ao carregador do proprio console
 * (porta 9021) sempre que a porta dela (9768) nao atende. Antes era enviada do PC a mao, e depois de um reinicio do
 * console o modo hardware ficava sem imagem. Ela sai sozinha apos 4 horas sem uso; a proxima conferida
 * a religa. */
extern const uint8_t captura_elf[], captura_elf_fim[];
__asm__(".section .rodata\n.global captura_elf\n.global captura_elf_fim\n.balign 16\ncaptura_elf:\n"
        ".incbin \"build/nexovr-capture.elf\"\ncaptura_elf_fim:\n.previous\n");
__asm__(".section .rodata\n.global vr1_elf\n.global vr1_elf_fim\n.balign 16\nvr1_elf:\n"
        ".incbin \"build/NexoVR-VR1.elf\"\nvr1_elf_fim:\n.previous\n");
/* FrameFive: the ELF loader (port 9021) takes one program at a time. Straight after rest mode a program sent to it can
 * hang there, and then nobody's programs load any more. So nothing goes to the loader by itself: only once when NexoVR
 * starts (the loader has just started us, so it works) and, if the sound part is gone, once per visit of the headset,
 * never in the first minute after waking up. */
#define DESCANSO_ACORDAR_MS 60000
static volatile uint64_t s_acordou_ms;   /* when the console last woke up; 0 = never since we started */
static volatile unsigned s_acordadas;
static void *vigiar_sono(void *x)        /* a 1 s nap that took over 15 s: the console was asleep */
{
    (void)x;
    for (;;) {
        struct timespec a, b;
        const uint64_t ms = agora_ms();
        clock_gettime(CLOCK_REALTIME, &a);
        usleep(1000000);
        clock_gettime(CLOCK_REALTIME, &b);
        const long long s = (long long)(b.tv_sec - a.tv_sec), m = (long long)((agora_ms() - ms) / 1000);
        if (s > 15 || m > 15) {
            s_acordou_ms = agora_ms();
            s_acordadas++;
            diga("acordou: %lld s parado; ao carregador, nada por 1 min", s > m ? s : m);
        }
    }
    return NULL;
}
static int s_envios = 1;                 /* how many times we may still send it: 1 at the start, 1 per visit */
/* call it often; 1 = the headset has just come, look at the sound part now */
static int captura_visita(void)
{
    static int no_quest;
    static unsigned acordadas;
    if (acordadas != s_acordadas) {      /* a connection from before the sleep is no visit */
        acordadas = s_acordadas;
        s_envios = 0;
    }
    const int q = biblioteca_ligada(), chegou = q && !no_quest;
    no_quest = q;
    if (chegou)
        s_envios = 1;
    return chegou;
}
static int captura_pode(void)
{
    return s_envios > 0 && (!s_acordou_ms || agora_ms() - s_acordou_ms >= DESCANSO_ACORDAR_MS);
}
static void captura_garantir(void)
{
    static unsigned falhas;
    static int conferida;
    if (!conferida) {                /* a primeira vez desta versao: a que estiver rodando e de antes, sai */
        conferida = 1;
        const int r = captura_tirar_antiga(9768, 4000);
        if (r)
            diga("captura: a que ja rodava %s", r > 0 ? "saiu; entra a desta versao" : "ainda nao saiu; tento de novo em 1 min");
    }
    int s = porta_local(9768);
    if (s >= 0) {                    /* ja esta ligada */
        close(s);
        falhas = 0;
        s_envios = 0;                /* this visit has its sound part: nothing left to send, also not on waking up */
        return;
    }
    if (!captura_pode())
        return;
    s_envios--;
    if ((s = porta_local(9021)) < 0) {
        if (falhas++ < 3)
            diga("captura: desligada, e o carregador do console (porta 9021) nao atende (erro %d)", errno);
        return;
    }
    const size_t n = (size_t)(captura_elf_fim - captura_elf);
    size_t foi = 0;
    while (foi < n) {
        const ssize_t k = send(s, captura_elf + foi, n - foi, 0);
        if (k <= 0)
            break;
        foi += (size_t)k;
    }
    shutdown(s, SHUT_WR);
    close(s);
    int ligou = 0;
    for (int i = 0; i < 50 && !ligou && foi == n; i++) {
        usleep(100000);
        const int t = porta_local(9768);
        if (t >= 0) {
            close(t);
            ligou = 1;
        }
    }
    if (ligou || falhas++ < 3)
        diga("captura: estava desligada; enviada ao carregador (%u de %u bytes): %s", (unsigned)foi, (unsigned)n,
             ligou ? "ligada" : "a porta 9768 nao abriu em 5 s");
    if (ligou)
        falhas = 0;
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    sair_do_antigo(PASTA_ANTIGA "/residente.pid", PASTA_ANTIGA "/residente.sair");
    if (!existe(PASTA) && existe(PASTA_ANTIGA))
        rename(PASTA_ANTIGA, PASTA);
    mkdir(PASTA, 0777);
    sair_do_antigo(VIVO, SAIR);
    unlink(SAIR);
    FILE *f = fopen(VIVO, "w");
    if (f) {
        fprintf(f, "%d\n", getpid());
        fclose(f);
    }
    rename(PASTA "/residente.log", PASTA "/residente_anterior.log");
    s_log = fopen(PASTA "/residente.log", "w");
    diga("NexoVR " NEXO_VERSAO " ligado, pid %d, sistema 0x%08x", getpid(), kernel_get_fw_version());
    biblioteca_preparar();  /* a lingua do console, antes do primeiro aviso */
    ler_pc();
    aviso(FALA("FrameFive " FF_VERSAO " ready. Open FrameFive on your Steam Frame", "FrameFive " FF_VERSAO " is klaar. Open FrameFive op je Steam Frame"));
    diga("FrameFive: programa do PS5, " FF_VERSAO " (NexoVR " NEXO_VERSAO ")");
    limpar_testes();
    pthread_t ta;
    if (pthread_create(&ta, NULL, vigiar_sono, NULL) == 0)
        pthread_detach(ta);
    if (pthread_create(&ta, NULL, ouvir_quest, NULL) == 0)
        pthread_detach(ta);
    cabo_iniciar();         /* o Quest no USB do console, se houver */
    vr1_iniciar();          /* o programa dos jogos de PS VR1 */
    biblioteca_iniciar();   /* a lista de jogos e o "abrir" do menu do Quest */
    const uint64_t ligou = agora_ms();
    uint64_t conferiu_ms = 0;
    while (!existe(SAIR)) {
        if (captura_visita())
            conferiu_ms = 0;
        if (!conferiu_ms || agora_ms() - conferiu_ms >= 60000) {   /* sem jogo aberto: a captura fica sempre pronta */
            captura_garantir();
            conferiu_ms = agora_ms();
        }
        char titulo[12];
        const pid_t pid = procurar(titulo);
        if (pid < 0) {
            usleep(10000);
            continue;
        }
        conferiu_ms = 0;             /* fechado o jogo, confere de novo logo */
        const intptr_t proc = kernel_get_proc(pid);
        ler_pc();
        esquecer();
        free(s_m.copia);
        memset(&s_m, 0, sizeof s_m);
        s_opcoes = 0;
        if ((f = fopen(PASTA "/opcoes.txt", "r"))) {
            if (fscanf(f, "%u", &s_opcoes) != 1)
                s_opcoes = 0;
            fclose(f);
            diga("opcoes de teste: %u", s_opcoes);
        }
        if (!strcmp(titulo, "PPSA12507") || !strcmp(titulo, "PPSA13416")) {   /* Synapse, Hubris: at 60, often just too late */
            s_opcoes |= MOD_OP_ELASTICO;
            diga("ritmo: a batida espera um pouco pelo quadro neste jogo");
        }
        if (!strcmp(titulo, "PPSA05666"))
            s_opcoes |= MOD_OP_OLHAR;   /* Horizon: without an answer about the eyes its sharp part is behind the player */
        if (poupa_este(titulo)) {
            s_opcoes |= MOD_OP_POUPA;
            diga("poupa: menos memoria e mais anotacoes neste jogo");
        }
        if (s_opcoes & MOD_OP_SOZINHO) {
            if (s_fim)
                s_opcoes |= MOD_OP_SO_OLHAR;
            else
                s_opcoes |= k_etapas[s_etapa];
            diga("teste por partes: etapa %d, chaves %u", s_etapa + 1, s_opcoes);
        }
        if (s_opcoes & MOD_OP_SO_OLHAR) {
            so_olhar(pid, proc);
            continue;
        }
        int dentro = adotar(pid) == 0;
        if (!dentro && agora_ms() - ligou < 300) {     /* ja estava aberto antes de nos: nao mexe nele */
            aviso(FALA("FrameFive: %s was already open. Close it and open it again", "FrameFive: %s stond al open. Sluit hem en open hem opnieuw"), titulo);
            continue;
        }
        const int entrou = dentro ? 0 : s_opcoes & (MOD_OP_PTRACE | MOD_OP_SO_ENTRADA) ? entrar(pid) : entrar_pela_porta(pid);
        if (entrou == 1) {           /* so a entrada: parou, soltou, e mais nada */
            so_olhar(pid, proc);
            continue;
        }
        if (!dentro && entrou == 0) {
            dentro = 1;
            if ((f = fopen(DENTRO, "w"))) {
                fprintf(f, "%d %llx %llx\n", pid, (unsigned long long)s_m.base, (unsigned long long)s_m.cabecalho);
                fclose(f);
            }
        }
        if (!dentro) {
            aviso(FALA("FrameFive: couldn't start VR in %s. Close it and open it again", "FrameFive: VR startte niet in %s. Sluit hem en open hem opnieuw"), titulo);
            continue;
        }
        if (s_opcoes & MOD_OP_SOZINHO)
            aviso("NexoVR: teste %d comecou, espere o aviso", s_etapa + 1);
        else
            aviso(FALA("FrameFive: VR on. Put on your Steam Frame", "FrameFive: VR staat aan. Zet je Steam Frame op"));
        servir(pid, proc);
    }
    diga("residente desligado");
    unlink(SAIR);
    unlink(VIVO);
    if (s_log)
        fclose(s_log);
    return 0;
}
