/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * O residente liga o programa de PS VR1 so ao abrir um jogo: carregador e programa de mentira, regras de verdade (residente/vr1.c). */
#define VR1_PASSO_US 10000
#define VR1_DESCANSO_MS 400
#define VR1_ESPERA_MS 800
#define VR1_FECHAR_MS 1500
#define VR1_CARREGADOR 47921
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../residente/vr1.c"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
const uint8_t vr1_elf[300000] = {0x7f, 'E', 'L', 'F'};
__asm__(".global vr1_elf_fim\n.set vr1_elf_fim, vr1_elf + 300000\n");
int g_pt = 1;
static volatile int s_jogo, s_envios, s_pid = 0, s_liga = 1, s_letra, s_com_jogo, s_proibido;
static volatile uint64_t s_fechou, s_enviou;
int jogo_aberto(void) { return s_jogo; }
int vr1_desligado(void) { return s_proibido; }
void diga(const char *f, ...) { va_list a; va_start(a, f); printf("   "); vprintf(f, a); puts(""); va_end(a); }
static int ouvir(int porta)
{
    int s = socket(AF_INET, SOCK_STREAM, 0), um = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &um, sizeof um);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)porta), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    return bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 4) ? -1 : s;
}
static __attribute__((noreturn)) void *carregador(void *x)
{
    const int ls = *(int *)x;
    for (;;) {
        const int c = accept(ls, NULL, NULL);
        static uint8_t b[400000];
        size_t n = 0;
        ssize_t k;
        while ((k = recv(c, b + n, sizeof b - n, 0)) > 0) n += (size_t)k;
        close(c);
        if (n != 300000 || memcmp(b, vr1_elf, n)) { puts("ERRADO: chegou diferente"); _exit(1); }
        if (s_jogo) s_com_jogo = 1;
        s_enviou = relogio();
        s_envios++;
        if (s_liga) s_pid = 100 + s_envios;
    }
}
static __attribute__((noreturn)) void *programa(void *x)
{
    const int ls = *(int *)x;
    for (;;) {
        const int c = accept(ls, NULL, NULL);
        char l = 0;
        recv(c, &l, 1, 0);
        const int32_t p = s_pid;
        if (p) { s_letra = l; send(c, &p, 4, MSG_NOSIGNAL); }   /* sem pid = o programa caiu */
        close(c);
    }
}
static int ruim;
static void ver(int ok, const char *o) { printf("%s: %s\n", ok ? "certo" : "ERRADO", o); ruim |= !ok; }
static void ms(int n) { usleep((unsigned)n * 1000); }
/* o residente de verdade ao abrir um jogo (recortado de residente/biblioteca.c por rodar.sh) */
static volatile int s_estado, s_tem_pedido, s_quer_fechar;
static volatile uint32_t s_resultado;
int e_vr1(const char *id, char n[128]);
void aviso(const char *f, ...);
#define sleep(n) usleep(1000)
#include "../build/abrir_real.inc"
#undef sleep
static volatile uint64_t s_abriu;
static volatile int s_abertos, s_avisos;
static char s_qual[16];
int e_vr1(const char *id, char n[128]) { n[0] = 0; return !strcmp(id, "CUSA20667"); }
void aviso(const char *f, ...) { va_list a; va_start(a, f); printf("   na TV: "); vprintf(f, a); puts(""); va_end(a); s_avisos++; }
static uint32_t f_grande(void) { return s_jogo ? 5 : 0; }
static int f_titulo(uint32_t id, char *t) { (void)id; strcpy(t, s_qual); return 0; }
static int f_fechar(uint32_t id) { (void)id; s_jogo = 0; s_fechou = relogio(); return 0; }
static int f_abrir(const char *t, const char **a, lnc_param *p) { (void)a; (void)p; snprintf(s_qual, sizeof s_qual, "%s", t); s_jogo = 1; s_abriu = relogio(); s_abertos++; return 0; }
static __attribute__((noreturn)) void *muda(void *x) { (void)x; ms(150); s_tem_pedido = 1; pthread_exit(NULL); }
int main(void)
{
    int a = ouvir(VR1_CARREGADOR), b = ouvir(PORTA_VR1);
    if (a < 0 || b < 0) return puts("portas ocupadas"), 1;
    pthread_t t;
    pthread_create(&t, NULL, carregador, &a);
    pthread_create(&t, NULL, programa, &b);
    L.abrir = f_abrir; L.fechar = f_fechar; L.grande = f_grande; L.titulo = f_titulo;
    vr1_iniciar();
    ms(900);
    ver(s_envios == 0, "parado: nada e ligado sozinho");
    abrir_jogo("PPSA02000");
    ver(s_abertos == 1 && s_envios == 0 && s_estado == 0, "jogo de PS VR2: abre direto, sem o programa de PS VR1");
    ms(700);
    s_pid = 7;                                /* sobrou um programa de versao anterior */
    abrir_jogo("CUSA20667");
    ver(s_envios == 1 && s_enviou - s_fechou >= 380, "PS VR1 com outro jogo aberto: fecha, espera o descanso e so entao liga");
    ver(s_abertos == 2 && s_abriu >= s_enviou && !strcmp(s_qual, "CUSA20667") && s_estado == 0, "e so abre o jogo depois de ligado");
    ver(vr1_ligado() && s_letra == 'p' && s_avisos == 1, "sabe a lingua, e avisou da espera");
    f_fechar(5);
    uint64_t q = relogio();
    abrir_jogo("CUSA20667");
    ver(s_envios == 1 && s_abertos == 3 && s_abriu - q < 200, "outro de PS VR1 em seguida: ja ligado, abre na hora");
    ms(50); f_fechar(5); ms(700); s_pid = 0;
    abrir_jogo("CUSA20667");
    ver(s_envios == 2 && s_abertos == 4, "o programa tinha caido: liga de novo");
    ms(50); f_fechar(5); s_pid = 0;           /* fechado fora do NexoVR, agora mesmo */
    pthread_create(&t, NULL, muda, NULL);
    abrir_jogo("CUSA20667");
    ver(s_envios == 2 && s_abertos == 4, "a pessoa escolheu outro durante a espera: desiste");
    s_tem_pedido = 0; ms(700); s_liga = 0;
    abrir_jogo("CUSA20667");
    ver(s_envios == 3 && s_abertos == 4 && s_estado == 2, "nao ligou: nao abre o jogo, e diz");
    s_proibido = 1;
    abrir_jogo("CUSA20667");
    ver(s_envios == 3 && s_abertos == 5, "sem_vr1: abre sem o programa");
    ver(!s_com_jogo, "nenhum envio com jogo aberto");
    return ruim;
}
