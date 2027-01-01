/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 *
 * fantasma - um PS VR2 que nao existe. Responde no lugar de libSceHmd2,
 * libSceVrTracker2 e da porta VideoOut 32. Nao chama nenhuma funcao real delas.
 *
 * Nao depende do app: so das tres funcoes "fan_host_*" que quem usa fornece
 * (relogio, log e, para quem mostra a imagem, o aviso de quadro enviado).
 *
 * Estruturas e valores: lidos no PS5VR (app_vr.c), no Ghost VR (psvr2.c) e nas
 * medicoes do VIVR (VR-DESIGN.md), todos GPL-3.0.
 */
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct { uint64_t size, align; } fan_size_align;

#define FAN_HMD_HANDLE   0x0e020000          /* o formato que o VIVR viu no headset real */
#define FAN_VO_HANDLE    0x7f320020
#define FAN_PAD_HANDLE   0x0e030000          /* +0 esquerdo, +1 direito; formato nosso */
#define FAN_QUEUE_FULL   ((int)0x8A72001A)   /* fila cheia do Hmd2, visto no PS5VR */
#define FAN_SEM_QUADRO   ((int)0x8A720019)   /* "esse quadro nao foi comecado": o plugin PSVR2 do Unity espera este */
#define FAN_ERROR        ((int)0x8A72FFFF)   /* recusa nossa, nao e um codigo da Sony */
/* O ritmo do headset muda com o jogo: taxa cheia = FAN_FRAME_US_PADRAO (90 Hz); meia taxa (o jogo pede "60 com
 * reprojecao para 120", como o No Man's Sky) = 60 Hz. Quem decide e o proprio jogo, em SetRenderConfig. */
#ifndef FAN_FRAME_US_PADRAO
#define FAN_FRAME_US_PADRAO 16667u           /* 60 quadros por segundo */
#endif
extern volatile unsigned fan_frame_us;
extern volatile int fan_sempre_60;          /* FrameFive: 60 even beats, whatever the game asks */
/* Chaves de teste ligadas com o jogo aberto (o modulo le /data/nexovr/v1, v2, v4, v8 uma vez por segundo; o
 * arquivo existir liga a chave). 1 = olho esquerdo so o mundo, direito so a camada de cima; 2 = a altura da
 * cabeca conta a partir de onde estava ao centralizar (centro na altura dos olhos, nao no chao); 4 = ignora o
 * pedido do jogo de centralizar; 8 = a cabeca nao sai do centro (so gira). Temporario: prova do Out of Bounds. */
extern volatile unsigned fan_ao_vivo;
/* A referencia que o jogo escolheu para as posicoes (sceVrTracker2SetCoordinateSystem): 0 o chao sob a cabeca, 1 os olhos
 * de quem centralizou (jogos sentados), 2 a sala. So a 1 muda a altura: as posicoes passam a contar a partir dos olhos. */
extern volatile int fan_coordenadas;
extern volatile float fan_altura_olhos;                /* a altura da cabeca ao centralizar, do chao, em metros */
static inline int fan_dos_olhos(void) { return fan_coordenadas == 1 || (fan_ao_vivo & 2); }
extern float fan_baixo_max;                           /* FrameFive: > 0 = the game is told no more than this downward */
void fan_campo(float k[4]);                            /* o campo de visao dito ao jogo: fora, dentro, cima, baixo */
#define FAN_FRAME_US ((uint64_t)fan_frame_us)
#define FAN_ADIANTE_TROCA 3  /* quadros comecados que ainda nao foram para a tela, no maximo (espera ate 40 ms) */
#define FAN_ADIANTE      2   /* quadros que o jogo pode ter na frente antes de esperar em BeginFrame */
#define FAN_MAX_PENDING  3   /* 2 travou o Beat Saber a 90 (BeginFrame recusado -> SetParam recusado) */

/* -- quem usa fornece ------------------------------------------------------ */
uint64_t fan_host_now_us(void);                        /* sceKernelGetProcessTime */
void     fan_host_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* -- controle e leitura ---------------------------------------------------- */
typedef struct {
    float pos[3], quat[4];           /* cabeca; x,y,z,w */
    float lin_vel[3], ang_vel[3];
    float eye_pos[2][3], eye_quat[2][4];
    uint32_t centro;                 /* quantas vezes a pessoa centralizou */
} fan_pose;
typedef struct {
    uint64_t begun, submitted, queue_full, poses, errors, esperas;
    uint64_t esperas_troca, folga_soma, folga_n, folga_maior;   /* quadros entre comecar e trocar na tela */
    int last_buffer;                 /* ultima imagem enviada, -1 = nenhuma */
    int vr_mode, vo_open;
} fan_stats;
void fan_pose_at(uint64_t time_us, fan_pose *out);     /* a cabeca simulada; 0 = agora */
void fan_get_stats(fan_stats *out);
/* O que o app disse do ultimo quadro que enviou (ReprojectionSetParam): de onde
 * a imagem foi desenhada. E o que quem mostra precisa para acertar o giro. */
typedef struct {
    uint64_t quadro;                 /* o numero do BeginFrame */
    int64_t arg;                     /* o numero que o jogo deu a esta troca (SetParam e flip): livre, nem sempre o do quadro */
    int imagem;                      /* -1 = nenhum quadro ainda */
    float tan[2][4];                 /* por olho: esquerda, direita, cima, baixo */
    float pos[3], quat[4];           /* a cabeca, x,y,z,w */
    float recorte[2][4];             /* por olho, na textura dele: u0, v0, largura, altura (0..1) */
    float recorte2[2][4];            /* o mesmo da segunda camada (a de cima: menus, textos), se houver */
    float tan2[2][4];                /* o campo de visao da camada de cima (cada camada diz o seu) */
    uint8_t num_mundo, num_cima;     /* qual camada registrada cada uma usa neste quadro (+0x04); num_cima 0xff = o jogo
                                        nao mandou a de cima neste quadro */
    uint8_t formato;                 /* como a TV o mostra: 0 = inteiro, igual; ver cabeca.h */
    uint8_t inteira;                 /* modo hardware: 1 = a imagem da TV traz so este quadro, na altura toda (jogo a 60);
                                        0 = dois quadros por imagem, um em cada metade (jogo acima de 60) */
    uint8_t plana;                   /* 1 = o jogo mandou uma tela plana (camada 0x12, SetParamWithBuffer): t_plana */
    uint8_t painel;                  /* 1 = a camada de cima e um painel plano (camada 0x11): uma textura so, sem curvas */
    uint8_t aviso, num_aviso;        /* painel plano (camada 0x11) por cima da camada de cima: 0 = nao ha; senao como painel */
    float tan3[2][4], recorte3[2][4]; /* onde ele fica em cada olho e o pedaco da textura (o "carregando" do HITMAN) */
    uint32_t t_plana[8];             /* a textura da tela plana, a mesma para os dois olhos */
    uint64_t previsto;               /* o instante que demos a este quadro (BeginFrame): acha a pose que entregamos */
} fan_quadro;
extern uint32_t fan_params, fan_param_multi;   /* SetParam feitos; o numero do ultimo com mais de uma camada (0 = nenhum) */
void fan_ultimo_quadro(fan_quadro *out);
/* Quem da a cabeca no lugar da onda. Devolve 0 enquanto nao tiver uma. */
void fan_set_cabeca(int (*fonte)(uint64_t time_us, fan_pose *out));
/* Os dois controles Sense. 0 = esquerdo, 1 = direito. */
typedef struct {
    int conectado, rastreado;
    uint32_t botoes, toques;         /* bits do scePad, FAN_BT_* */
    uint8_t stick[2], gatilho;       /* 128 = centro, y para baixo; 0..255 */
    float pos[3], quat[4], lin_vel[3], ang_vel[3];
} fan_controle;
enum {
    FAN_BT_CREATE = 0x1, FAN_BT_L3 = 0x2, FAN_BT_R3 = 0x4, FAN_BT_OPTIONS = 0x8, FAN_BT_L2 = 0x100,
    FAN_BT_R2 = 0x200, FAN_BT_L1 = 0x400, FAN_BT_R1 = 0x800, FAN_BT_TRIANGULO = 0x1000,
    FAN_BT_CIRCULO = 0x2000, FAN_BT_XIS = 0x4000, FAN_BT_QUADRADO = 0x8000,
};
/* O Sense aponta 32 graus abaixo da mira (valor do Ghost VR, xr_session.c). */
#define FAN_SENSE_GRAUS  32.0f
void fan_set_controles(int (*fonte)(int lado, uint64_t time_us, fan_controle *out));
void fan_controle_at(int lado, uint64_t time_us, fan_controle *out);   /* sem fonte: desligado */
uint8_t fan_vibracao(int lado);      /* a maior forca pedida desde a ultima leitura; 0 = parado */
void fan_qmul(const float a[4], const float b[4], float o[4]);
void fan_qrot(const float q[4], const float v[3], float o[3]);
/* Preenche os olhos a partir da cabeca: distancia (m) e inclinacao para baixo (graus). */
void fan_olhos(fan_pose *p, float distancia, float graus_abaixo);

/* -- libSceHmd2 ------------------------------------------------------------ */
int fan_sceHmd2Initialize(const void *param);
int fan_sceHmd2Terminate(void);
int fan_sceHmd2Open(int user_id, int type, int index, const void *param);
int fan_sceHmd2Close(int handle);
int fan_sceHmd2GetDeviceInformation(void *info);
int fan_sceHmd2GetDeviceInformationByHandle(int handle, void *info);
int fan_sceHmd2GetFieldOfViewWithoutHandle(void *fov);
int fan_sceHmd2GetFieldOfView(int handle, void *fov);
fan_size_align fan_sceHmd2ReprojectionQueryBufferSizeAlign(void);
fan_size_align fan_sceHmd2ReprojectionQueryDisplayBufferSizeAlign(void);
int fan_sceHmd2ReprojectionInitialize(const void *param, const void *reserved);
int fan_sceHmd2ReprojectionTerminate(void);
int fan_sceHmd2ReprojectionEnableVrMode(uint64_t mode);
int fan_sceHmd2ReprojectionDisableVrMode(void);
int fan_sceHmd2ReprojectionBeginFrame(uint64_t frame);
int fan_sceHmd2ReprojectionGetPredictedDisplayTime(uint64_t frame, uint64_t *time);
int fan_sceHmd2ReprojectionSetParam(uint32_t buffer, uint64_t frame, const void *param, const void *trace);
int fan_sceHmd2ReprojectionSetRenderConfig(uint64_t half_rate, uint64_t r0, uint64_t r1);
fan_size_align fan_sceHmd2ReprojectionQuerySeeThroughBufferSizeAlign(void);
int fan_sceHmd2ReprojectionGetStatus(void *status);
/* libSceVrSetupDialog: a janela "ligue o PS VR2" */
int fan_sceVrSetupDialogInitialize(void);
int fan_sceVrSetupDialogTerminate(void);
int fan_sceVrSetupDialogOpen(const void *param);
int fan_sceVrSetupDialogClose(void);
int fan_sceVrSetupDialogUpdateStatus(void);
int fan_sceVrSetupDialogGetStatus(void);
int fan_sceVrSetupDialogGetResult(int32_t *resultado);
fan_size_align fan_sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign(void);
fan_size_align fan_sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign(void);
int fan_sceHmd2ReprojectionSetMirroringOption(const void *opt);
int fan_sceHmd2ReprojectionEnableMirroring(const void *param);
int fan_sceHmd2ReprojectionDisableMirroring(void);

/* -- libSceVrTracker2 ------------------------------------------------------ */
int fan_sceVrTracker2QueryMemory(const void *param, void *out);
int fan_sceVrTracker2Initialize(const void *param);
int fan_sceVrTracker2RegisterDevice(int type, int handle);
int fan_sceVrTracker2GetResult(const void *param, void *result);
int fan_sceVrTracker2UnregisterDevice(int handle);
int fan_sceVrTracker2Finalize(void);
int fan_sceVrTracker2SetCoordinateSystem(int qual);
int fan_sceVrTracker2GetCoordinateSystem(int *qual);
int fan_sceVrTracker2LocateCoordinateSystem(int qual, void *pose);
int fan_sceVrTracker2GetPlayAreaBoundaryGeometry(void *contorno);
int fan_sceVrTracker2GetPlayAreaOrientedBoundingBox(void *caixa);

/* -- libScePad, so os controles Sense (tipos 3 e 4) ------------------------ */
int fan_scePadOpen(int user, int type, int index, const void *param);
int fan_scePadVrControllerReadState(int handle, void *state);
int fan_scePadVrControllerReadCombinedState(int esq, int dir, void *state);
int fan_scePadVrControllerGetDeviceInformation(int handle, void *info);
int fan_scePadVrControllerSetVibrationMode(int handle, int mode);
int fan_scePadVrControllerSetVibration(int handle, uint8_t intensity);

/* -- VideoOut, so a porta 32 (a do headset) -------------------------------- */
int  fan_sceVideoOutOpen(int user_id, int bus_type, int index, const void *param);
int  fan_sceVideoOutClose(int handle);
void fan_sceVideoOutSetBufferAttribute2(void *attr, uint64_t format, uint32_t tiling, uint32_t width,
                                        uint32_t height, uint64_t option, uint32_t r0, uint64_t r1);
int  fan_sceVideoOutRegisterBuffers2(int handle, int set_index, int start_index, void *buffers,
                                     int count, void *attr, int category, void *option);
int  fan_sceVideoOutUnregisterBuffers(int handle, int set_index);
int  fan_sceVideoOutSubmitFlip(int handle, int index, int flip_mode, int64_t flip_arg);
int  fan_sceVideoOutConfigureOutput(int handle, uint64_t mode, const void *options, const void *r0,
                                    uint64_t r1);
