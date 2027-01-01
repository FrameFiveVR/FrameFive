/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * Ligar o NexoVR no PS5 pelo app: as regras de quando pode enviar, o envio a um PS5 de mentira e as telas (menu.c de verdade).
 * Com uma pasta como argumento, grava as telas em SVG. */
#define _GNU_SOURCE
#include "../app_quest/src/menu.c"
#include "../app_quest/src/atualizar.c"
static const char *s_resposta = "";
static char s_mandado[480];
static void falso_relato(const char *u, const char *a, char *c, size_t n) { (void)u; snprintf(s_mandado, sizeof s_mandado, "%s", a); snprintf(c, n, "%s", s_resposta); }
#undef RELATO_URL
#define RELATO_URL "https://exemplo"
#define atu_java_relato falso_relato
#include "../app_quest/src/relatar.c"
#undef atu_java_relato

static int s_erros;
#define CHECA(x) do { if (!(x)) { printf("FALHOU linha %d: %s\n", __LINE__, #x); s_erros++; } } while (0)

/* -- o pincel: SVG -- */
static FILE *S;
static void cor(uint32_t c, const char *o) { if (S) fprintf(S, " %s=\"#%06x\" %s-opacity=\"%.3f\"", o, c & 0xffffff, o, (double)(c >> 24) / 255); }
static void pinta(uint32_t c, float g) { if (g > 0) { if (S) fprintf(S, " fill=\"none\" stroke-width=\"%g\"", (double)g); cor(c, "stroke"); } else cor(c, "fill"); if (S) fputs("/>\n", S); }
#define P(...) do { if (S) fprintf(S, __VA_ARGS__); } while (0)
int tela_iniciar(JavaVM *v, int w, int h, float e) { (void)v; (void)w; (void)h; (void)e; return 0; }
void tela_limpar(void) {}
void tela_retangulo(float x, float y, float w, float h, float r, uint32_t c) { P("<rect x=\"%g\" y=\"%g\" width=\"%g\" height=\"%g\" rx=\"%g\"", (double)x, (double)y, (double)w, (double)h, (double)r); pinta(c, 0); }
void tela_contorno(float x, float y, float w, float h, float r, float g, uint32_t c) { P("<rect x=\"%g\" y=\"%g\" width=\"%g\" height=\"%g\" rx=\"%g\"", (double)x, (double)y, (double)w, (double)h, (double)r); pinta(c, g); }
void tela_degrade(float x, float y, float w, float h, int p, uint32_t a, uint32_t b) { (void)x; (void)y; (void)w; (void)h; (void)p; (void)a; (void)b; }
void tela_circulo(float x, float y, float r, uint32_t c, float g) { P("<circle cx=\"%g\" cy=\"%g\" r=\"%g\"", (double)x, (double)y, (double)r); pinta(c, g); }
void tela_linha(float a, float b, float c, float d, float g, uint32_t k) { P("<line x1=\"%g\" y1=\"%g\" x2=\"%g\" y2=\"%g\"", (double)a, (double)b, (double)c, (double)d); pinta(k, g); }
void tela_poligono(const float *v, int n, uint32_t c, float g) { P("<polygon points=\""); for (int i = 0; i < n; i++) P("%g,%g ", (double)v[2 * i], (double)v[2 * i + 1]); P("\""); pinta(c, g); }
float tela_medir(const char *t, float tam, int p) { int n = 0; for (; *t; t++) n += (*t & 0xc0) != 0x80; return (float)n * tam * (p > 1 ? 0.535f : 0.51f); }
static char s_escrito[8192];
float tela_texto(const char *t, float x, float y, float tam, int p, uint32_t c, int al)
{
    P("<text x=\"%g\" y=\"%g\" font-size=\"%g\" font-weight=\"%d\" text-anchor=\"%s\"", (double)x, (double)y, (double)tam, p > 1 ? 500 : p ? 400 : 300, al == 1 ? "middle" : al ? "end" : "start");
    cor(c, "fill");
    P(">%s</text>\n", t);
    if (strlen(s_escrito) + strlen(t) + 2 < sizeof s_escrito) { strcat(s_escrito, t); strcat(s_escrito, "|"); }
    return tela_medir(t, tam, p);
}
void *tela_abrir_png(const uint8_t *p, size_t n) { (void)p; (void)n; return NULL; }
void *tela_abrir_png_fora(const uint8_t *p, size_t n, int m) { (void)p; (void)n; (void)m; return NULL; }
void tela_soltar_fora(void *i) { (void)i; }
void tela_imagem(void *i, float x, float y, float w, float h, float r, int o) { (void)i; (void)x; (void)y; (void)w; (void)h; (void)r; (void)o; }
void tela_imagem_cobrir(void *i, float x, float y, float w, float h, float r, int o) { tela_imagem(i, x, y, w, h, r, o); }
void tela_enviar(unsigned t) { (void)t; }
void tela_enviar_parte(unsigned t, float w, float h) { (void)t; (void)w; (void)h; }
int tela_abrir_link(const char *u) { (void)u; return 0; }

/* -- o resto do app -- */
biblioteca_t g_bib = {.trava = PTHREAD_MUTEX_INITIALIZER};
teste_t g_teste; medidas_t g_med; info_t g_info = {.w = 2304, .h = 2534};
modelo_t g_modelo = {.nome = "Quest 2"};
_Atomic int g_bateria = 72, g_tv_quer;
ps5_t g_ps5 = {.trava = PTHREAD_MUTEX_INITIALIZER};
int g_saida_srgb;
static int s_lig;
static uint64_t s_hora = 1000000000;
uint64_t agora_us(void) { return s_hora; }
int biblio_ligada(void) { return s_lig; }
int biblio_no_cabo(void) { return 0; }
int rede_no_cabo(void) { return 0; }
uint32_t rede_ip_ps5(void) { return htonl(INADDR_LOOPBACK); }
void biblio_abrir(const char *i) { (void)i; }
void biblio_pedir_fundo(const char *i) { (void)i; }
void biblio_testar(void) {}
void biblio_atualizar_app(void) {}
int biblio_pedir_registro(void) { return 0; }
static char s_cab[1600];
int diario_inteiro(void) { return 1; }
int diario_gravar(const char *a, const char *c) { (void)a; snprintf(s_cab, sizeof s_cab, "%s", c); return 0; }
void diario_anexar(const uint8_t *d, uint32_t n) { (void)d; (void)n; }
void diario(int p, const char *f, ...) { (void)p; (void)f; }
void video_mandar_kbps(int k) { (void)k; }
void video_mandar_codec(int k) { (void)k; }
int video_kbps(void) { return 70000; }
int video_largura(void) { return 3840; }
int video_altura(void) { return 2160; }
int video_e_hevc(void) { return 1; }
double desenho_silencio(double a) { (void)a; return 0; }
float entrada_segura(void) { return 0; }
int entrada_recentrou(void) { return 0; }
void entrada_recentrar(void) {}
void entrada_toque(int m, float f) { (void)m; (void)f; }
void entrada_analogico(int m, float xy[2]) { (void)m; xy[0] = xy[1] = 0; }
void som_bip(int q) { (void)q; }
unsigned tv_textura(float r[2]) { (void)r; return 0; }

/* -- o programa que vem dentro do app -- */
static uint8_t s_elf[2000000];
AAsset *AAssetManager_open(AAssetManager *m, const char *n, int k) { (void)m; (void)k; return strcmp(n, "nexovr-ps5.elf") ? NULL : (AAsset *)s_elf; }
const void *AAsset_getBuffer(AAsset *a) { return a; }
off64_t AAsset_getLength64(AAsset *a) { (void)a; return sizeof s_elf; }
void AAsset_close(AAsset *a) { (void)a; }

/* -- um PS5 de mentira na porta do carregador -- */
static _Atomic int s_envios, s_vazias;
static _Atomic long s_certos;
static void *carregador(void *x)
{
    const int o = *(int *)x;
    static uint8_t b[sizeof s_elf + 1];
    for (;;) {
        const int fd = accept(o, NULL, NULL);
        size_t n = 0;
        for (ssize_t k; n < sizeof b && (k = recv(fd, b + n, sizeof b - n, 0)) > 0;) n += (size_t)k;
        close(fd);
        if (!n) { s_vazias++; continue; }
        s_certos += n == sizeof s_elf && !memcmp(b, s_elf, n);
        s_envios++;
    }
    return NULL;
}
static char s_jogo_ps5[16];
static void passa(double seg) { for (double f = 0; f < seg; f += 0.5) { s_hora += 500000; memcpy(g_bib.aberto, s_jogo_ps5, 16); ligar_quadro(agora_ms(), s_jogo_ps5, 1); usleep(300); } }
static void aperta(int tipo, int a) { const alvo_t t = {.tipo = tipo, .a = a}; clicar(&t); }
static int enviados(void) { for (int i = 0; i < 100 && atomic_load(&g_atu.envio) == 1; i++) usleep(20000); usleep(50000); return s_envios; }
static const char *s_dest;
static int tela(const char *n, const char *tem)
{
    char c[300];
    if (s_dest) { snprintf(c, sizeof c, "%s/%s.svg", s_dest, n); S = fopen(c, "w"); }
    P("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"1320\" height=\"900\" font-family=\"Roboto\"><rect width=\"1320\" height=\"900\" fill=\"#08090c\"/>\n");
    s_escrito[0] = 0;
    desenhar_tudo();
    P("</svg>\n");
    if (S) fclose(S);
    S = NULL;
    const int ok = strstr(s_escrito, tem) != NULL;
    if (!ok) printf("na tela %s faltou: %s\n   %s\n", n, tem, s_escrito);
    return ok;
}
static int alvo_de(int tipo) { for (int i = 0; i < s_nalvos; i++) if (s_alvos[i].tipo == tipo) return 1; return 0; }

int main(int argc, char **argv)
{
    s_dest = argc > 1 ? argv[1] : NULL;
    CHECA(atu_mais_nova("1.0.2", "1.0.1") && atu_mais_nova("1.0.10", "1.0.9") && atu_mais_nova("2.0.0", "1.99.99"));
    CHECA(!atu_mais_nova("1.0.1", "1.0.1") && !atu_mais_nova("1.0.0", "1.0.1") && !atu_mais_nova("lixo", "1.0.1") && !atu_mais_nova("1.0.2", ""));
    CHECA(atu_versao("1.0") < 0 && atu_versao("1..2") < 0 && atu_versao("1.0.2.3") < 0 && atu_versao("1.0.2-beta") < 0);
    CHECA(atu_de_casa(0xc0a80f03) && atu_de_casa(0x0a000001) && atu_de_casa(0xac10ffff) && !atu_de_casa(0x08080808) && !atu_de_casa(0xac200001));
    CHECA(atu_ip("8.8.8.8") == -1 && atu_ip("192.168.1.") == -1 && atu_ip("") == -1);

    for (size_t i = 0; i < sizeof s_elf; i++) s_elf[i] = (uint8_t)(i * 31 >> 3);
    memcpy(s_elf, "\177ELF", 4);
    int o = socket(AF_INET, SOCK_STREAM, 0), sim = 1;
    setsockopt(o, SOL_SOCKET, SO_REUSEADDR, &sim, sizeof sim);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(PORTA_CARREGADOR), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    if (bind(o, (struct sockaddr *)&a, sizeof a) || listen(o, 8)) { perror("porta 9021"); return 1; }
    pthread_t t;
    pthread_create(&t, NULL, carregador, &o);
    static ANativeActivity at;
    s_at = &at;
    g_aj.lingua = 2;
    M.aba = 0;
    M.hover_tipo = -1;

    /* achar: so quem atende */
    const uint32_t gente[3] = {htonl(0x7f000002), htonl(0x7f000003), htonl(INADDR_LOOPBACK)};
    CHECA(quem_atende(gente, 1, 300) == 0 || quem_atende(gente, 1, 300) == gente[0]);
    CHECA(quem_atende(gente + 2, 1, 1000) == gente[2]);

    /* 1: procurando, com o botao do IP */
    passa(1);
    CHECA(atomic_load(&g_atu.procura) == 1 && tela("0_procurando", "Procurando o PS5") && alvo_de(A_DIGITAR));
    atomic_store(&g_atu.ps5, htonl(INADDR_LOOPBACK));
    atomic_store(&g_atu.conferiu, 1);
    strcpy(g_atu.nova, APP_VERSAO);
    CHECA(tela("1_encontrado", "Ligar no PS5") && strstr(s_escrito, "Versão mais nova") && alvo_de(A_LIGAR));
    aperta(A_LIGAR, 0);
    CHECA(tela("2_pergunta", "Tem jogo aberto no PS5?") && !alvo_de(A_LIGAR) && !alvo_de(A_ABA));

    /* acabou de fechar: nada sai antes de 1 minuto */
    aperta(A_PERGUNTA, 0);
    passa(18);
    CHECA(tela("3_espera", "Ligando em 42 s"));
    passa(41);
    CHECA(enviados() == 0);
    passa(1.5);
    CHECA(enviados() == 1 && s_certos == 1);
    CHECA(tela("4_ligando", "Ligando no PS5"));
    /* o PS5 ligou para ca, com a versao certa */
    s_lig = 1;
    g_bib.n = 6;
    strcpy(g_bib.versao_ps5, APP_VERSAO);
    passa(1);
    CHECA(U.ligando_ms == 0 && recado_vivo() && s_recado.t == T_LIGOU);
    s_recado.t = 0;
    CHECA(tela("5_conectado", "Conectado") && strstr(s_escrito, "Ativo") && !alvo_de(A_NOVA));

    /* versao velha no PS5: com jogo aberto, nada; fechou: 1 minuto contado da hora em que fechou */
    strcpy(g_bib.versao_ps5, "1.0.0");
    strcpy(s_jogo_ps5, "PPSA01234");
    passa(5);
    CHECA(tela("6_jogo_aberto", "Feche o jogo para atualizar") && !alvo_de(A_NOVA));
    aperta(A_NOVA, 0);
    CHECA(U.envia_ms == 0);
    s_jogo_ps5[0] = 0;
    passa(20);
    CHECA(tela("7_versao_nova", "Versão nova") && alvo_de(A_NOVA));
    aperta(A_NOVA, 0);
    CHECA(U.envia_ms - agora_ms() > 39000 && U.envia_ms - agora_ms() < 41000);
    passa(10);
    strcpy(s_jogo_ps5, "CUSA00001");        /* abriu outro jogo no meio da espera: desiste */
    passa(1);
    CHECA(U.envia_ms == 0);
    passa(120);
    CHECA(enviados() == 1);
    s_jogo_ps5[0] = 0;
    passa(90);                              /* parado ha mais de 1 minuto: vai na hora */
    aperta(A_NOVA, 0);
    passa(1);
    CHECA(enviados() == 2 && s_certos == 2);
    strcpy(g_bib.versao_ps5, APP_VERSAO);
    passa(1);
    CHECA(U.ligando_ms == 0 && !U.atualiza);

    /* cancelar; o PS5 ligar sozinho; ninguem atendendo */
    s_lig = 0;
    atomic_store(&g_atu.ps5, htonl(INADDR_LOOPBACK));
    aperta(A_LIGAR, 0); aperta(A_PERGUNTA, 0); passa(5); aperta(A_CANCELAR, 0); passa(90);
    CHECA(enviados() == 2);
    aperta(A_LIGAR, 0); aperta(A_PERGUNTA, 0); passa(5); s_lig = 1; passa(90);
    CHECA(enviados() == 2);
    s_lig = 0;
    atomic_store(&g_atu.ps5, htonl(0x7f000001 + 1));
    shutdown(o, SHUT_RDWR); close(o);
    aperta(A_LIGAR, 0); aperta(A_PERGUNTA, 1); passa(1);
    CHECA(enviados() == 2);
    passa(1);
    CHECA(s_recado.t == T_LIGOU_NAO && atomic_load(&g_atu.ps5) == 0);
    s_recado.t = 0;

    /* o app velho: baixa primeiro; e a janela do IP */
    s_lig = 1;
    strcpy(g_atu.nova, "9.0.0");
    CHECA(tela("8_app_novo", "NexoVR 9.0.0"));
    atu_baixar();
    atomic_store(&g_atu.baixa, 42);
    CHECA(tela("9_baixando", "Baixando 42%"));
    atomic_store(&g_atu.baixa, 300);
    passa(1);
    CHECA(s_recado.t == T_BAIXAR_NAO && atomic_load(&g_atu.baixa) == -1);
    s_recado.t = 0;
    s_lig = 0;
    aperta(A_DIGITAR, 0);
    for (const char *c = "192x168x1x20"; *c; c++) aperta(A_TECLA, *c == 'x' ? 9 : *c == '0' ? 10 : *c - '1');
    CHECA(!strcmp(U.ip, "192.168.1.20"));
    for (int i = 0; i < 9; i++) aperta(A_TECLA, 1);
    CHECA(strlen(U.ip) == 15);
    for (int i = 0; i < 5; i++) aperta(A_TECLA, 11);
    CHECA(!strcmp(U.ip, "192.168.1."));
    CHECA(tela("10_ip", "IP do PS5"));
    aperta(A_PROCURAR, 0);
    CHECA(s_recado.t == T_IP_RUIM);
    g_aj.lingua = 1;
    CHECA(tela("11_ingles", "PS5 IP address"));
    aperta(A_FECHAR, 0);
    CHECA(U.janela == 0);

    /* o relato */
    g_aj.lingua = 2;
    g_bib.n = 1;
    strcpy(g_bib.jogos[0].id, "PPSA01234");
    strcpy(g_bib.jogos[0].nome, "Beat Saber");
    strcpy(R.jogo, "");
    relato_quadro("PPSA01234");
    relato_quadro("");                      /* caiu: continua sendo dele que se fala */
    M.aba = 2; M.sec = 4;
    aperta(A_RELATAR, 0);
    CHECA(tela("12_relato_vazio", "Jogo: Beat Saber") && strstr(s_escrito, "O que aconteceu?") && !alvo_de(A_ABA) && s_nalvos < 128);
    aperta(A_REL, 1);
    CHECA(R.janela == 1 && s_recado.t == T_REL_VAZIO);
    s_recado.t = 0;
    aperta(A_LETRA, 16); aperta(A_LETRA, 32);
    CHECA(tela("13_acentos", "ã") && R.folha == 2);
    aperta(A_LETRA, 8); aperta(A_LETRA, 31); aperta(A_LETRA, 30); aperta(A_LETRA, 0);
    CHECA(!strcmp(R.texto, "jã 1") && R.folha == 1);
    aperta(A_LETRA, 29); aperta(A_LETRA, 29); aperta(A_LETRA, 29);
    CHECA(!strcmp(R.texto, "j"));           /* o acento sai inteiro */
    R.texto[0] = 0; R.folha = 0;
    rel_por(R.texto, "o jogo fecha quando eu começo a segunda música, mas só quando o som do quest está ligado e eu já joguei uma vez antes, ");
    rel_por(R.texto, "na primeira vez funciona normal");
    CHECA(tela("14_relato", "Enviar"));
    s_resposta = "";
    aperta(A_REL, 1);
    CHECA(tela("15_enviando", "Enviando") && !alvo_de(A_REL));
    for (int i = 0; i < 100 && atomic_load(&g_relato.estado) == 1; i++) usleep(10000);
    relato_quadro("");
    CHECA(R.janela == 1 && R.texto[0] && s_recado.t == T_RELATAR_OK);   /* nao deu: o texto fica */
    CHECA(!strncmp(s_cab, "NexoVR report\n\no jogo fecha", 27) && strstr(s_cab, "(Beat Saber)") && strstr(s_mandado, "nexovr-report.txt"));
    s_recado.t = 0;
    s_resposta = "4K7Q";
    aperta(A_REL, 1);
    for (int i = 0; i < 100 && atomic_load(&g_relato.estado) == 1; i++) usleep(10000);
    relato_quadro("");
    CHECA(R.janela == 3 && !R.texto[0] && tela("16_enviado", "4K7Q"));
    aperta(A_REL, 0);
    CHECA(R.janela == 0);
    aperta(A_RELATAR, 0);
    for (int i = 0; i < 500; i++) aperta(A_LETRA, i % 3 ? 9 : 19);   /* uma palavra sem fim, com letras de 2 bytes */
    CHECA(strlen(R.texto) <= RELATO_MAX && tela("17_cheio", "Enviar"));
    printf("%s: ligar no PS5 pelo app (%d envios certos)\n", s_erros ? "FALHOU" : "OK", (int)s_certos);
    return s_erros != 0;
}
