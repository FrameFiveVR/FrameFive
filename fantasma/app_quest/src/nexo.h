/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * O menu do NexoVR no Quest: biblioteca, conexao, configuracoes e a barra de baixo. */
#pragma once
#include "comum.h"

#include <jni.h>
#include <stddef.h>

/* -- tela.c: o pincel (Canvas do Android) ----------------------------------------- */
int tela_iniciar(JavaVM *vm, int w, int h, float escala);
int tela_largura_px(void), tela_altura_px(void);
void tela_limpar(void);
void tela_retangulo(float x, float y, float w, float h, float r, uint32_t argb);
void tela_degrade(float x, float y, float w, float h, int em_pe, uint32_t de, uint32_t ate);
void tela_contorno(float x, float y, float w, float h, float r, float grossura, uint32_t argb);
void tela_circulo(float x, float y, float r, uint32_t argb, float grossura);
void tela_poligono(const float *xy, int n, uint32_t argb, float grossura);   /* fechado; grossura 0 = cheio */
int tela_abrir_link(const char *url);   /* no navegador do Quest; 0 = abriu */
void tela_atividade(void *atividade);
void tela_linha(float x0, float y0, float x1, float y1, float grossura, uint32_t argb);
float tela_medir(const char *t, float tam, int peso);
float tela_texto(const char *t, float x, float y, float tam, int peso, uint32_t argb, int alinha);
void *tela_abrir_png(const uint8_t *png, size_t n);
void tela_imagem(void *img, float x, float y, float w, float h, float r, int opaco);
void tela_imagem_cobrir(void *img, float x, float y, float w, float h, float r, int opaco);   /* preenche, cortando o que sobra */
void *tela_abrir_png_fora(const uint8_t *png, size_t n, int max_lado);   /* de outra linha (a da rede); reduz ate max_lado */
void tela_soltar_fora(void *img);
void tela_enviar(unsigned tex);
void tela_enviar_parte(unsigned tex, float w, float h);   /* so o canto de cima (o aviso por cima do jogo) */
void tela_subir_parte(unsigned tex, const void *px, int passo, int w, int h);   /* menu.c */
void tela_subir_textura(unsigned tex, const void *px, int w, int h);   /* menu.c */

/* -- biblio_rede.c: a porta 47362 (o residente do PS5 liga) ------------------------- */
#define PORTA_BIBLIOTECA 47362
#define MAX_JOGOS 48
typedef struct {
    char id[16], nome[128];
    uint8_t *png;
    size_t npng;
    int vr1;        /* jogo de PS VR1 (de PS4): aparece como "experimental" */
    void *img;      /* Bitmap aberto pelo menu (so a linha do desenho mexe) */
} jogo_t;
typedef struct {
    pthread_mutex_t trava;
    jogo_t jogos[MAX_JOGOS];
    int n, completa;          /* completa = chegou o fim da lista */
    uint32_t versao_lista;    /* muda quando a lista muda */
    char aberto[16];          /* jogo aberto no PS5 agora */
    int estado;               /* 0 nada, 1 abrindo, 2 erro */
    int recado;                /* FrameFive: why the PS5 says the game closed: 1 a missing file, 2 a crash; the menu reads and clears it */
    uint32_t resultado;
    char lingua_ps5[8];
    double visto_ms;          /* ultima mensagem do residente */
    char fundo_id[16];        /* a arte de fundo que temos (um jogo por vez) */
    void *fundo_img;          /* Bitmap; so com a trava */
    uint32_t fundo_versao;
    uint32_t app_novo;        /* a versao do app que o PS5 tem guardada para instalar (0 = nenhuma) */
    char versao_ps5[16];
    char versao_ff[16];        /* FrameFive: the version of the ELF on the PS5; empty = an older one that does not say */
} biblioteca_t;
extern biblioteca_t g_bib;
void biblio_iniciar(void);
int biblio_ligada(void);
void biblio_abrir(const char *id);
void biblio_pedir_fundo(const char *id);
void biblio_fechar_jogo(void);
void biblio_atualizar_app(void);
int biblio_pedir_registro(void);   /* 1 = pedido; chega depois e vai para o relatorio */
typedef struct { int estado, cabo; float mbps; double ini, de, ult, buraco, bytes; } teste_t;   /* 0 nada, 1 medindo, 2 pronto, 3 nao deu */
extern teste_t g_teste;
void biblio_testar(void);

/* -- menu.c ---------------------------------------------------------------------------- */
typedef struct {
    int nitidez, volume, cores;   /* 0..2; 0..100; 0 naturais, 1 vivas */
} perfil_t;
typedef struct {
    perfil_t p;
    int qual;                 /* 0 automatica, 3 a que a pessoa escolheu (kbps) */
    int kbps, teto_wifi, teto_cabo, hz, vibrar, ambiente, lingua, sessoes, lembrete;   /* teto_*: o que o teste de conexao achou */
    int programa;             /* 1 = a compressao por programa no PS5 em vez do chip */
    int res, nivel, teto;     /* tela do app: 0 automatica, 1..4; nivel: onde a automatica parou; teto: ate onde ja se sabe que da */
    int debug, dicas, sons, apresentou;
    int plano, pos_alt, pos_dist;        /* menu plano em vez de curvo; altura (cm) e distancia (cm) deixadas com a alca */
    int tela_hz;               /* FrameFive: the display's rate; 0 = 72 Hz (saves battery), 1 = 90, 2 = 120, 3 = follows the game */
    int leve;                  /* FrameFive: smaller pictures over Wi-Fi: 0 no, 3 light, 1 some, 2 most */
    int olhos;                 /* FrameFive: 1 = the headset's eye tracking goes to the game; read when the app starts */
    int ritmo;                 /* FrameFive: every picture its own 1/60 s (ritmo.h) */
    int firme;                 /* FrameFive: steady aim; 0 = off, 1 = normal, 2 = strong */
    int angulo;                /* FrameFive: degrees the aim is turned up, to suit the controller in the hand */
    int bib_tam;               /* FrameFive: how big the library shows the games; 0 = large, 1 = medium, 2 = small */
    int bib_lista, bib_tipo;   /* biblioteca: 0 capas, 1 lista; 0 todos, 1 VR2, 2 VR1 */
} ajustes_t;
extern ajustes_t g_aj;
extern _Atomic int g_menu_aberto;
void ajustes_ler(const char *pasta);
void ajustes_gravar(void);
float ajuste_nitidez(void);
int ajuste_kbps(void);        /* a taxa do caminho em uso: cabo ou Wi-Fi */
float ajuste_volume(void);
void ajuste_cor(float cor[3]);   /* brilho somado, contraste, saturacao */

/* -- principal.c: o aparelho e as medidas dos ultimos 5 s --------------------------------- */
typedef struct { char nome[64]; int forte, tipo; } modelo_t;   /* forte: Quest 3 e 3S; tipo: aparelho.h */
extern modelo_t g_modelo;
typedef struct { float chegam, abrir, gpu, tela, mbps, pior; int w, h; } info_t;
extern info_t g_info;
extern _Atomic int g_bateria;
void som_bip(int qual);       /* som.c: 1 passar, 2 clicar, 3 pronto */
void entrada_toque(int m, float forca);

/* -- tv.c: a Tela do PS5 ------------------------------------------------------------------ */
extern _Atomic int g_tv_quer;
void tv_receber(int tipo, const uint8_t *m, uint32_t n, int chave, int w, int h);
void tv_fechou(void);
unsigned tv_textura(float recorte[2]);
