/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * As telas do menu, desenhadas pelo codigo de verdade (menu.c e tela.c) com dados de mentira. */
#define tela_subir_textura gl_subir_textura
#define tela_subir_parte gl_subir_parte
#include "../../app_quest/src/menu.c"
#undef tela_subir_textura
#undef tela_subir_parte

static const char *s_dest, *s_nome;
static void gravar(const char *px, int passo, int w, int h)
{
    char a[300];
    snprintf(a, sizeof a, "%s/%s_%dx%d.rgba", s_dest, s_nome, w, h);
    FILE *f = fopen(a, "wb");
    if (!f) return;
    for (int y = 0; y < h; y++) fwrite(px + (size_t)y * (size_t)passo * 4, 4, (size_t)w, f);
    fclose(f);
}
void tela_subir_textura(unsigned t, const void *px, int w, int h) { (void)t; gravar(px, w, w, h); }
void tela_subir_parte(unsigned t, const void *px, int passo, int w, int h) { (void)t; gravar(px, passo, w, h); }

biblioteca_t g_bib = {.trava = PTHREAD_MUTEX_INITIALIZER};
teste_t g_teste;
medidas_t g_med;
info_t g_info = {60, 4.1f, 5.2f, 120, 118, 21, 2304, 2534};
modelo_t g_modelo = {.nome = "Quest 2"};
_Atomic int g_bateria = 72, g_tv_quer;
ps5_t g_ps5 = {.trava = PTHREAD_MUTEX_INITIALIZER};
uint64_t agora_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u; }
int g_saida_srgb, s_lig = 1, s_cabo_ = 1;
int biblio_ligada(void) { return s_lig; }
void biblio_abrir(const char *i) { (void)i; }
void biblio_pedir_fundo(const char *i) { (void)i; }
void biblio_testar(void) {}
void biblio_atualizar_app(void) {}
int biblio_pedir_registro(void) { return 0; }
atualizar_t g_atu = {.baixa = -1};
void atu_enviar(void) {}
int atu_ip(const char *t) { (void)t; return -1; }
void atu_baixar(void) {}
int atu_continuar(void) { return 0; }
relato_t g_relato;
void relato_enviar(const char *a) { (void)a; }
int biblio_no_cabo(void) { return s_cabo_; }
int rede_no_cabo(void) { return s_cabo_; }
void video_mandar_kbps(int k) { (void)k; }
void video_mandar_codec(int k) { (void)k; }
int video_kbps(void) { return ajuste_kbps(); }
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

static void tira(const char *n) { s_nome = n; desenhar_tudo(); }
static void hud(const char *n, int tipo) { s_nome = n; hud_desenho(tipo); }

JNIEXPORT void JNICALL Java_Prova_telas(JNIEnv *e, jclass c, jstring pasta)
{
    (void)c;
    s_dest = (*e)->GetStringUTFChars(e, pasta, NULL);
    JavaVM *vm;
    (*e)->GetJavaVM(e, &vm);
    snprintf(s_pasta, sizeof s_pasta, "/nao/existe");
    menu_iniciar(vm, "pt", 1);
    static const char *J[][2] = {{"PPSA15035", "Beat Saber"}, {"PPSA05666", "Horizon Call of the Mountain"}, {"PPSA02110", "No Man's Sky"},
                                 {"PPSA20472", "Paint the Town Red VR"}, {"PPSA12507", "Synapse"}, {"PPSA24156", "Gran Turismo 7"}, {"CUSA00001", "Astro Bot Rescue Mission"}};
    for (int i = 0; i < 7; i++) {
        snprintf(g_bib.jogos[i].id, 16, "%s", J[i][0]);
        snprintf(g_bib.jogos[i].nome, 128, "%s", J[i][1]);
        g_bib.jogos[i].vr1 = i == 6;
        {   /* as capas, se alguem as deixou no Quest (nao ficam no projeto) */
            char q[80];
            snprintf(q, sizeof q, "/data/local/tmp/prova_capas/%s.png", J[i][0]);
            FILE *f = fopen(q, "rb");
            if (f) { g_bib.jogos[i].png = malloc(4 << 20); g_bib.jogos[i].npng = fread(g_bib.jogos[i].png, 1, 4 << 20, f); fclose(f); }
        }
    }
    g_bib.n = 7;
    snprintf(g_bib.versao_ps5, 16, "1.0.0");
    snprintf(g_bib.lingua_ps5, 8, "pt-BR");
    g_stat[0] = 60; g_stat[1] = 62; g_stat[2] = 0.8f; g_stat[3] = 120;
    s_opac = 1;
    M.hover_tipo = 0;
    const int m = meta_de("PPSA05666", 1);
#define APONTA(t, x, y) (M.hover_tipo = (t), M.hover_a = (x), M.hover_b = (y))
    M.aba = 1; APONTA(A_JOGO, 1, 0); tira("bib");
    s_meta[m].fav = 1; APONTA(A_JOGO, 5, 0); g_aj.bib_lista = 1; tira("bib_lista"); g_aj.bib_lista = 0;
    APONTA(0, 0, 0); g_aj.bib_tipo = 2; tira("bib_vr1"); g_aj.bib_tipo = 0;
    for (int i = 7; i < 14; i++) { g_bib.jogos[i] = g_bib.jogos[i - 7]; g_bib.jogos[i].id[8] = 'x'; }
    g_bib.n = 14; tira("bib_paginas"); g_bib.n = 7; s_meta[m].fav = 0;
    M.aba = 0; s_vivo = 0; s_ps5 = 1; snprintf(s_ip, sizeof s_ip, "x"); g_teste.estado = 2; g_teste.mbps = 312; tira("conexao"); g_teste.estado = 0;
    s_lig = 0; s_ps5 = 0; tira("procurando"); s_lig = 1; s_ps5 = 1;
    M.aba = 2;
    static const char *sec[6] = {"cfg_video", "cfg_som", "cfg_controles", "cfg_lingua", "cfg_avancado", "cfg_sobre"};
    for (int i = 0; i < 6; i++) { M.sec = i; g_aj.p.volume = 70; tira(sec[i]); }
    s_cabo_ = 0; M.sec = 0; tira("cfg_wifi"); s_cabo_ = 1;
    g_aj.lingua = 1; tira("en_video"); M.sec = 2; tira("en_controles"); M.sec = 4; tira("en_avancado"); M.sec = 5; tira("en_sobre"); M.aba = 0; tira("en_conexao"); g_aj.lingua = 0;
    snprintf(g_bib.aberto, 16, "PPSA05666"); snprintf(s_jogo, 16, "PPSA05666");
    s_vivo = 1;
    for (int i = 0; i < 75; i++) { const int k = s_nhist++ % N_HIST; s_hist[k].mbps = 148; s_hist[k].ms = 62; s_hist[k].fps = 60; }
    {   FILE *a = fopen("/data/local/tmp/prova_arte.png", "rb");
        if (a) { static uint8_t z[24 << 20]; const size_t k = fread(z, 1, sizeof z, a); fclose(a); g_bib.fundo_img = tela_abrir_png_fora(z, k, 1920); snprintf(g_bib.fundo_id, 16, "PPSA05666"); } }
    tira("jogando"); M.modo = MODO_MINI; tira("lateral"); M.ajustes = 1; tira("lateral_ajustes");
    g_aj.lingua = 1; s_cabo_ = 0; tira("en_lateral"); g_aj.lingua = 0; s_cabo_ = 1; M.ajustes = 0;
    M.modo = MODO_CHEIO; s_carregando = 1; snprintf(M.espera, 16, "PPSA05666"); snprintf(M.abrindo, 16, "PPSA05666"); tira("carregando");
    s_cabo_ = 0; s_queda = 4; hud("hud_queda", H_QUEDA); s_queda = 1; hud("hud_espera", H_QUEDA);
    g_aj.debug = 1; hud("hud_sinal", H_SINAL); hud("hud_dica", H_DICA1);
    LOGI("prova: fim");
}
