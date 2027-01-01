/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * Ver fantasma.h. */
#include "fantasma.h"

#include <math.h>
#include <pthread.h>
#include <string.h>
#include <unistd.h>

/* Cada resposta falsa aparece no log na primeira vez que e pedida. */
#define FIRST(...)                                                            \
    do {                                                                      \
        static int logged;                                                    \
        if (!__atomic_exchange_n(&logged, 1, __ATOMIC_RELAXED))               \
            fan_host_log("[falso] " __VA_ARGS__);                             \
    } while (0)

#define PI_F 3.14159265f
#define FRAME_SLOTS 16               /* tempos guardados; mais que a fila */

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
volatile unsigned fan_frame_us = FAN_FRAME_US_PADRAO;
volatile int fan_sempre_60;
volatile unsigned fan_ao_vivo;
volatile int fan_coordenadas = 2;
volatile float fan_altura_olhos = 1.6f;
static int s_disse_ritmo;
static struct {
    struct { uint64_t frame, time; } slot[FRAME_SLOTS];
    uint64_t last_time;              /* quando o ultimo quadro comecado aparece */
    fan_stats st;
    int registered;                  /* imagens registradas na porta 32 */
    fan_quadro param[FRAME_SLOTS], ultimo;
} s = {.st = {.last_buffer = -1}, .ultimo = {.imagem = -1}};

/* -- a cabeca --------------------------------------------------------------- */
void fan_qmul(const float a[4], const float b[4], float o[4])
{
    const float r[4] = {
        a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
        a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
        a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
        a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2],
    };
    memcpy(o, r, sizeof r);
}

void fan_qrot(const float q[4], const float v[3], float o[3])
{
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float tx = 2 * (y * v[2] - z * v[1]), ty = 2 * (z * v[0] - x * v[2]), tz = 2 * (x * v[1] - y * v[0]);
    const float r[3] = {v[0] + w * tx + (y * tz - z * ty), v[1] + w * ty + (z * tx - x * tz),
                        v[2] + w * tz + (x * ty - y * tx)};
    memcpy(o, r, sizeof r);
}

/* Uma onda de `period_s`: valor e velocidade. A fase sai do tempo inteiro em
 * microssegundos, para nao perder precisao depois de horas ligado. */
static void wave(uint64_t t, double period_s, float amp, float *value, float *rate)
{
    const uint64_t p = (uint64_t)(period_s * 1e6);
    const double w = 2.0 * 3.14159265358979 / period_s;
    const double a = w * ((double)(t % p) / 1e6);
    *value = (float)(amp * sin(a));
    *rate = (float)(amp * w * cos(a));
}

void fan_olhos(fan_pose *p, float distancia, float graus)
{
    const float a = -graus * PI_F / 360.0f;
    const float baixo[4] = {sinf(a), 0, 0, cosf(a)};
    for (int e = 0; e < 2; e++) {
        const float meio[3] = {(e ? 0.5f : -0.5f) * distancia, 0, 0};
        float d[3];
        fan_qrot(p->quat, meio, d);
        for (int i = 0; i < 3; i++)
            p->eye_pos[e][i] = p->pos[i] + d[i];
        fan_qmul(p->quat, baixo, p->eye_quat[e]);
    }
}

static int (*s_fonte)(uint64_t, fan_pose *);
void fan_set_cabeca(int (*fonte)(uint64_t, fan_pose *)) { s_fonte = fonte; }

void fan_pose_at(uint64_t t, fan_pose *o)
{
    if (s_fonte && s_fonte(t, o))
        return;
    if (!t)
        t = fan_host_now_us();
    memset(o, 0, sizeof *o);
    float yaw, yaw_v, pitch, pitch_v, sway, sway_v;
    wave(t, 8.0, 20.0f * PI_F / 180.0f, &yaw, &yaw_v);       /* 20 graus para cada lado em 8 s */
    wave(t, 11.0, 5.0f * PI_F / 180.0f, &pitch, &pitch_v);
    wave(t, 8.0, 0.03f, &sway, &sway_v);                     /* 3 cm para os lados */

    const float qy[4] = {0, sinf(yaw * 0.5f), 0, cosf(yaw * 0.5f)};
    const float qx[4] = {sinf(pitch * 0.5f), 0, 0, cosf(pitch * 0.5f)};
    fan_qmul(qy, qx, o->quat);
    o->pos[0] = sway;
    o->pos[1] = fan_dos_olhos() ? 0 : 1.6f;
    o->lin_vel[0] = sway_v;
    /* em torno dos eixos do mundo: giro em Y mais a inclinacao no X ja girado */
    const float ax[3] = {pitch_v, 0, 0};
    fan_qrot(qy, ax, o->ang_vel);
    o->ang_vel[1] += yaw_v;

    fan_olhos(o, 0.063f, 5.0f);      /* o PS5VR mediu os olhos do headset real 5 graus abaixo */
}

/* -- os controles ----------------------------------------------------------- */
static int (*s_controles)(int, uint64_t, fan_controle *);
static uint8_t s_vibra[2], s_vibra_pico[2];
/* FrameFive: a strength the game set once and never touched again stops by itself (After the Fall left the right hand
 * buzzing for good). A game that goes on asking keeps its vibration. */
#define VIBRA_SOLTA_US 1500000
static uint64_t s_vibra_quando[2];
void fan_set_controles(int (*fonte)(int, uint64_t, fan_controle *)) { s_controles = fonte; }

void fan_controle_at(int lado, uint64_t t, fan_controle *o)
{
    if (s_controles && s_controles(lado, t, o))
        return;
    memset(o, 0, sizeof *o);
    o->stick[0] = o->stick[1] = 128;
    o->quat[3] = 1;
}

uint8_t fan_vibracao(int lado)
{
    pthread_mutex_lock(&s_lock);
    const uint8_t v = s_vibra_pico[lado & 1];
    static int soltas;
    int solta = 0;
    if (s_vibra[lado & 1] && fan_host_now_us() - s_vibra_quando[lado & 1] > VIBRA_SOLTA_US) {
        solta = s_vibra[lado & 1];
        s_vibra[lado & 1] = 0;
    }
    s_vibra_pico[lado & 1] = s_vibra[lado & 1];
    pthread_mutex_unlock(&s_lock);
    if (solta && soltas++ < 20)
        fan_host_log("vibracao: lado %d ficou em %d sem o jogo pedir de novo: parei", lado & 1, solta);
    return v;
}

void fan_get_stats(fan_stats *out)
{
    pthread_mutex_lock(&s_lock);
    *out = s.st;
    pthread_mutex_unlock(&s_lock);
}

void fan_ultimo_quadro(fan_quadro *out)
{
    pthread_mutex_lock(&s_lock);
    *out = s.ultimo;
    pthread_mutex_unlock(&s_lock);
}

static int refuse(const char *what)
{
    pthread_mutex_lock(&s_lock);
    const uint64_t n = ++s.st.errors;
    pthread_mutex_unlock(&s_lock);
    if (n <= 20)
        fan_host_log("[falso] RECUSADO: %s", what);
    return FAN_ERROR;
}

/* -- libSceHmd2 ------------------------------------------------------------- */
int fan_sceHmd2Initialize(const void *param) { (void)param; FIRST("Hmd2Initialize"); return 0; }
int fan_sceHmd2Terminate(void) { FIRST("Hmd2Terminate"); return 0; }

int fan_sceHmd2Open(int user_id, int type, int index, const void *param)
{
    (void)param;
    FIRST("Hmd2Open tipo %d indice %d", type, index);
    (void)user_id;
    return FAN_HMD_HANDLE;
}

int fan_sceHmd2Close(int handle) { FIRST("Hmd2Close"); return handle == FAN_HMD_HANDLE ? 0 : refuse("Hmd2Close: handle"); }

int fan_sceHmd2GetDeviceInformation(void *info)
{
    FIRST("GetDeviceInformation: ligado, na cabeca, 63 mm");
    if (!info)
        return refuse("GetDeviceInformation: ponteiro nulo");
    /* A ficha tem 28 bytes (o No Man's Sky guarda outros dados logo depois). Ele so aceita o
     * headset com o estado 0 e os numeros de 8 e 12 diferentes de zero.
     * +8 e +12 sao a tela INTEIRA, os dois olhos lado a lado: 4000 x 2040. Lido no programa do Horizon Call of
     * the Mountain: quando o headset responde "desligado" (estado 2) ele mesmo preenche a ficha com
     * 4000, 2040 e a palavra 0x104015b3 em +16, e dai tira o tamanho de cada olho (metade da largura). Com 2000
     * aqui ele desenhava cada olho com 1000 x 2040 (visto no registro: textura 2000x2040, desenhado 1000x2040),
     * metade da nitidez na horizontal. +16 leva os mesmos numeros de reserva do jogo.
     * +24 e a distancia da imagem, em metros (float): 2, como no Othervisor, de bps2414 (GPL-3.0-or-later,
     * github.com/bps2414/othervisor, ps5/libraries/hmd2.c, image_distance_m). Ia zero, e o No Man's Sky usa esse numero
     * para achar o ponto olhado (eboot 0x2287da8): com zero o ponto caia dentro da cabeca, e a area nitida ia para o
     * canto (cabeca parada) ou saia do avesso (cabeca andando). Conferido rodando esse trecho do jogo no PC com 0 e 2. */
    uint8_t *b = info;
    const uint32_t tela[3] = {4000, 2040, 0x104015b3u};
    memset(b, 0, 28);
    memcpy(b + 8, tela, sizeof tela);
    b[20] = 1;                       /* na cabeca */
    b[21] = 63;                      /* distancia entre os olhos, mm */
    const float imagem = 2.0f;       /* a que distancia a imagem aparece, m */
    memcpy(b + 24, &imagem, 4);
    return 0;
}

int fan_sceHmd2GetDeviceInformationByHandle(int handle, void *info)
{
    FIRST("GetDeviceInformationByHandle");
    return handle == FAN_HMD_HANDLE ? fan_sceHmd2GetDeviceInformation(info) : refuse("GetDeviceInformationByHandle: handle");
}

/* O campo que dizemos ao jogo: fora, dentro, cima, baixo (tangentes). Maior do que o Quest mostra, de proposito: num giro
 * rapido, a imagem que chega e de ~60 ms antes, e o que entra na vista ja tem de estar desenhado. O Quest 2 mostra
 * 0.933 / 1.000 / 1.111 / 1.192: sobram ~8 graus de cada lado e ~5 em cima e embaixo. Nos registros, com 60..80 ms de
 * atraso, a maior virada de cada 5 s passava 7,5 graus na metade das vezes; 11 custava nitidez (testes/riscos.py). Um Quest que mostra mais (Quest 3) manda o dele antes de o
 * jogo perguntar e ganha a sua folga. Decidido uma vez: o espelho usa os mesmos numeros. */
#ifndef FAN_SEM_REDE
#include "cabeca.h"
#endif
float fan_baixo_max;
void fan_campo(float k[4])
{
    static float s[4];
    static int feito;
    if (!feito) {
        static const float padrao[4] = {1.25f, 1.34f, 1.34f, 1.44f};
        memcpy(s, padrao, sizeof s);
#ifndef FAN_SEM_REDE
        cab_visao v;
        cab_ver_visao(&v);
        for (int i = 0; i < 4; i++)
            if (v.tan[i] > s[i] && v.tan[i] < 2.2f)
                s[i] = v.tan[i];
#endif
        if (fan_baixo_max > 0 && s[3] > fan_baixo_max)
            s[3] = fan_baixo_max;
        feito = 1;
        fan_host_log("campo dito ao jogo: %.3f %.3f %.3f %.3f", (double)s[0], (double)s[1], (double)s[2], (double)s[3]);
    }
    memcpy(k, s, sizeof s);
}

int fan_sceHmd2GetFieldOfViewWithoutHandle(void *fov)
{
    FIRST("GetFieldOfViewWithoutHandle");
    if (!fov)
        return refuse("GetFieldOfView: ponteiro nulo");
    float k[4];
    fan_campo(k);
    memcpy(fov, k, sizeof k);
    return 0;
}

/* A mesma, pelo numero do headset (o Horizon Call of the Mountain pede esta; sem resposta ela ia para a biblioteca da
 * Sony, que sem o PS VR2 nao devolve o campo de visao, e o jogo ficava em tela preta). */
int fan_sceHmd2GetFieldOfView(int handle, void *fov)
{
    static int dito;
    if (!dito++)
        fan_host_log("[falso] GetFieldOfView pelo headset 0x%x", (unsigned)handle);
    return fan_sceHmd2GetFieldOfViewWithoutHandle(fov);
}

fan_size_align fan_sceHmd2ReprojectionQueryBufferSizeAlign(void)
{
    FIRST("QueryBufferSizeAlign");
    return (fan_size_align){0x110000, 0x10000};   /* o PS VR2 pede 0x100828 (Othervisor); era 1 MiB, menor */
}

fan_size_align fan_sceHmd2ReprojectionQueryDisplayBufferSizeAlign(void)
{
    FIRST("QueryDisplayBufferSizeAlign");
    return (fan_size_align){1u << 20, 0x10000};       /* ninguem usa: nao gastar a memoria do jogo */
}

int fan_sceHmd2ReprojectionInitialize(const void *param, const void *reserved)
{
    (void)param; (void)reserved;
    FIRST("ReprojectionInitialize");
    return 0;
}

int fan_sceHmd2ReprojectionTerminate(void) { FIRST("ReprojectionTerminate"); return 0; }

int fan_sceHmd2ReprojectionEnableVrMode(uint64_t mode)
{
    FIRST("EnableVrMode 0x%llx (o modo VR real nao foi ligado)", (unsigned long long)mode);
    pthread_mutex_lock(&s_lock);
    s.st.vr_mode = 1;
    pthread_mutex_unlock(&s_lock);
    return 0;
}

int fan_sceHmd2ReprojectionDisableVrMode(void)
{
    FIRST("DisableVrMode");
    pthread_mutex_lock(&s_lock);
    s.st.vr_mode = 0;
    s.st.last_buffer = -1;
    memset(s.slot, 0, sizeof s.slot);
    s.last_time = 0;
    pthread_mutex_unlock(&s_lock);
    return 0;
}

/* Cada quadro comecado ganha um instante numa grade de 60 Hz, sempre depois do
 * anterior. Um quadro sai da fila quando seu instante passa. */
static int s_folga_extra;
static int s_vaga_dada, s_vaga_seg, s_vaga_justas, s_vaga_mais;
static uint64_t s_vaga_de;
/* O HITMAN numera os quadros de 4 em 4: sem descobrir o passo, dois quadros em andamento contavam como oito, e o freio
 * da fila (abaixo) agia a toa. O passo e o menor avanco visto nas ultimas 64 vezes. Com s_lock. */
static uint64_t s_passo = 1;
static void medir_passo(uint64_t quadro)
{
    static uint64_t antes, menor;
    static int n, iguais;
    const uint64_t d = quadro - antes;
    antes = quadro;
    if (d < 1 || d > 64)
        return;
    if (!menor || d < menor)
        menor = d, iguais = 0;
    iguais += d == menor;
    if (++n < 64)
        return;
    /* um pulo solto nao muda o passo (o HITMAN da um de 1 em 1 ao carregar a fase): tem de ser a maioria */
    if (iguais < 32)
        menor = s_passo;
    if (menor != s_passo)
        fan_host_log("ritmo: o jogo numera os quadros de %llu em %llu", (unsigned long long)menor, (unsigned long long)menor), s_folga_extra = 0;
    s_passo = menor;
    menor = 0;
    n = iguais = 0;
}

int fan_sceHmd2ReprojectionBeginFrame(uint64_t frame)
{
    FIRST("BeginFrame %llu", (unsigned long long)frame);
    /* Espera em vez de recusar: se o jogo ja tem 1 quadro na frente, ele aguarda aqui ate a vez dele. Assim
     * pede a pose da cabeca mais tarde (pose mais nova = menos atraso). Recusar travou o Beat Saber;
     * esperar e o que o headset de verdade faz. A fila dura (FAN_MAX_PENDING) continua de reserva. */
    for (int volta = 0; volta < 40; volta++) {
        const uint64_t agora = fan_host_now_us();
        pthread_mutex_lock(&s_lock);
        const uint64_t g = (agora / FAN_FRAME_US + 1) * FAN_FRAME_US;
        const uint64_t tt = s.last_time + FAN_FRAME_US > g ? s.last_time + FAN_FRAME_US : g;
        const uint64_t limite = g + (FAN_ADIANTE - 1) * FAN_FRAME_US;
        /* Como o headset de verdade: nao deixa o jogo comecar quadros demais antes de mostrar os anteriores.
         * Sem isto, um tranco (carregar a fase) deixava ~12 quadros presos entre comecar e trocar, para sempre:
         * a imagem saia ~140 ms depois da pose (Paint the Town Red, No Man's Sky). Vale para qualquer jogo. */
        const uint64_t trocado = s.ultimo.quadro;
        if (volta == 0)
            medir_passo(frame);
        const int na_frente = trocado && frame > trocado && frame - trocado < 1000 * s_passo ? (int)((frame - trocado) / s_passo) : 0;
        if (volta == 0 && na_frente) {
            s.st.folga_soma += (uint64_t)na_frente;
            s.st.folga_n++;
            if ((uint64_t)na_frente > s.st.folga_maior) s.st.folga_maior = (uint64_t)na_frente;
        }
        /* Jogo que anda sempre com um quadro a mais em andamento do que o limite (Unreal com linha propria para a GPU:
         * o Synapse tinha sempre 4, o limite era 3, e este freio o segurava 17 a 20 vezes por segundo com as trocas
         * saindo normalmente; medido). Isso nao e fila presa, e o jeito do jogo: ganha uma vaga, uma vez so.
         * A fila presa de verdade (12 quadros depois de um tranco) passa do limite por mais de um e continua freada. */
        if (volta == 0 && !s_vaga_dada) {
            const int lim = FAN_ADIANTE_TROCA + s_folga_extra;
            if (agora - s_vaga_de >= 1000000) {
                s_vaga_seg = s_vaga_justas >= 10 && !s_vaga_mais ? s_vaga_seg + 1 : 0;
                s_vaga_justas = s_vaga_mais = 0;
                s_vaga_de = agora;
                if (s_vaga_seg >= 3) {
                    s_vaga_dada = 1;
                    s_folga_extra++;
                    fan_host_log("ritmo: o jogo anda sempre com %d quadros em andamento e as trocas saem; o limite passa de %d para %d", lim + 1, lim, lim + 1);
                }
            }
            s_vaga_justas += na_frente == lim + 1;
            s_vaga_mais += na_frente > lim + 1;
        }
        const int cedo = na_frente > FAN_ADIANTE_TROCA + s_folga_extra;
        pthread_mutex_unlock(&s_lock);
        if (tt <= limite && !cedo)
            break;
        if (volta == 0)
            s.st.esperas++;
        if (cedo) {
            if (volta == 0)
                s.st.esperas_troca++;
            if (volta >= 2 * (int)(FAN_FRAME_US / 1000)) {   /* esperou 2 quadros e nada foi pra tela: esse jogo
                                                                  precisa de fila maior; da mais uma vaga e segue */
                if (s_folga_extra < 12) {
                    s_folga_extra++;
                    fan_host_log("ritmo: o jogo precisa de mais quadros na fila; agora %d", FAN_ADIANTE_TROCA + s_folga_extra);
                }
                break;
            }
            usleep(1000);
            continue;
        }
        const uint64_t falta = tt - limite;
        usleep((useconds_t)(falta < 1000 ? 1000 : falta > FAN_FRAME_US ? FAN_FRAME_US : falta));
    }
    const uint64_t now = fan_host_now_us();
    pthread_mutex_lock(&s_lock);
    const uint64_t grid = (now / FAN_FRAME_US + 1) * FAN_FRAME_US;
    const uint64_t t = s.last_time + FAN_FRAME_US > grid ? s.last_time + FAN_FRAME_US : grid;
    if (t > grid + (FAN_MAX_PENDING - 1) * FAN_FRAME_US) {
        s.st.queue_full++;
        pthread_mutex_unlock(&s_lock);
        return FAN_QUEUE_FULL;
    }
    s.last_time = t;
    s.slot[frame % FRAME_SLOTS].frame = frame;
    s.slot[frame % FRAME_SLOTS].time = t;
    s.st.begun++;
    pthread_mutex_unlock(&s_lock);
    return 0;
}

int fan_sceHmd2ReprojectionGetPredictedDisplayTime(uint64_t frame, uint64_t *time)
{
    FIRST("GetPredictedDisplayTime");
    if (!time)
        return refuse("GetPredictedDisplayTime: ponteiro nulo");
    pthread_mutex_lock(&s_lock);
    const uint64_t t = s.slot[frame % FRAME_SLOTS].frame == frame ? s.slot[frame % FRAME_SLOTS].time : 0;
    pthread_mutex_unlock(&s_lock);
    if (!t)
        return FAN_SEM_QUADRO;
    *time = t;
    return 0;
}

/* O segundo argumento do SetParam e o numero da troca (flipArg), e o jogo poe nele o que quiser; o Othervisor (bps2414,
 * GPL-3.0-or-later) o trata assim. Quase todos poem o numero do quadro; o Resident Evil 4 poe o instante previsto, e
 * recusar deixava o headset sem imagem nenhuma. A ordem: o numero do quadro, o instante, o instante escrito na camada
 * (+0x88), o quadro mais novo. Um numero vizinho dos quadros comecados e de um BeginFrame recusado: continua recusado
 * (o Beat Saber conta com isso). Devolve a vaga, ou -1. Com s_lock. */
static int vaga_do_quadro(uint64_t arg, const uint8_t *camada)
{
    uint64_t na_camada = 0;
    int novo = -1;
    if (camada && camada[0] == 0x10)
        memcpy(&na_camada, camada + 0x88, 8);
    if (s.slot[arg % FRAME_SLOTS].time && s.slot[arg % FRAME_SLOTS].frame == arg)
        return (int)(arg % FRAME_SLOTS);
    for (int i = 0; i < FRAME_SLOTS; i++)
        if (s.slot[i].time && s.slot[i].time == arg)
            return i;
    for (int i = 0; i < FRAME_SLOTS; i++)
        if (s.slot[i].time && (novo < 0 || s.slot[i].time > s.slot[novo].time))
            novo = i;
    if (novo < 0 || arg - s.slot[novo].frame + 1000 <= 2000)
        return -1;
    for (int i = 0; i < FRAME_SLOTS; i++)
        if (s.slot[i].time && s.slot[i].time == na_camada)
            return i;
    return novo;
}

uint32_t fan_params, fan_param_multi;   /* SetParam feitos; o numero do ultimo com mais de uma camada (0 = nenhum) */
int fan_sceHmd2ReprojectionSetParam(uint32_t buffer, uint64_t frame, const void *param, const void *trace)
{
    (void)trace;
    FIRST("SetParam imagem %u quadro %llu", buffer, (unsigned long long)frame);
    if (!param)
        return refuse("SetParam: ponteiro nulo");
    pthread_mutex_lock(&s_lock);
    /* param: {camadas, quantas, ...}; a camada como o PS5VR a preenche (0x148 bytes) */
    const uint8_t *camada;
    int32_t camadas;
    memcpy(&camada, param, sizeof camada);
    memcpy(&camadas, (const uint8_t *)param + 8, 4);
    const uint64_t arg = frame;
    const int vaga = vaga_do_quadro(arg, camadas > 0 ? camada : NULL), ok = vaga >= 0;
    if (ok) {
        frame = s.slot[vaga].frame;
        static int dito;
        if (frame != arg && !dito++)
            fan_host_log("[falso] o jogo numera as trocas do jeito dele: %llu e o quadro %llu", (unsigned long long)arg,
                         (unsigned long long)frame);
    }
    {   /* ha quantos quadros o jogo mandou mais de uma camada pela ultima vez (ver esp_espera_gpu) */
        const uint32_t n = __atomic_add_fetch(&fan_params, 1, __ATOMIC_RELAXED);
        if (camadas > 1)
            __atomic_store_n(&fan_param_multi, n, __ATOMIC_RELAXED);
    }
    /* a do mundo e a primeira de tipo 0x10; a segunda de tipo 0x10, se houver, vai por cima (menus e textos: o Horizon
     * Call of the Mountain desenha o menu nela, com o mundo preto atras) */
    const uint8_t *cima = NULL, *plana = NULL;
    if (camada && camadas > 0) {     /* o tipo da camada mudou (tela plana <-> VR): a camada inteira, para conferir o formato */
        static int antes = -1, ditos;
        const int agora = camada[0] | camadas << 8;
        if (agora != antes && ditos++ < 12) {
            uint32_t w[96] = {0};        /* 0x148 bytes = 82 palavras; as linhas do registro vao de 16 em 16 */
            memcpy(w, camada, 0x148);
            fan_host_log("[falso] quadro %llu imagem %u: %d camadas, a primeira do tipo 0x%x, a segunda 0x%x", (unsigned long long)frame, buffer, camadas, camada[0],
                         camadas > 1 ? camada[0x148] : 0);
            for (int i = 0; i < 0x148 / 4; i += 16)
                fan_host_log("[falso]   +0x%03x: %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x", i * 4,
                             w[i], w[i + 1], w[i + 2], w[i + 3], w[i + 4], w[i + 5], w[i + 6], w[i + 7], w[i + 8], w[i + 9],
                             w[i + 10], w[i + 11], w[i + 12], w[i + 13], w[i + 14], w[i + 15]);
        }
        antes = agora;
    }
    /* Camada 0x12 (Gran Turismo 7, por sceHmd2ReprojectionSetParamWithBuffer): uma tela plana, como a de cinema do
     * PS VR2; a textura vem na propria camada (+0x08), a mesma para os dois olhos. Medido. */
    if (ok && camada && camadas > 0 && camada[0] == 0x12)
        plana = camada;
    for (int i = 0; ok && !plana && camada && i < camadas && i < 8; i++)
        if (camada[i * 0x148] == 0x10) {
            for (int j = i + 1; j < camadas && j < 8; j++)
                if (camada[j * 0x148] == 0x10) {
                    cima = camada + j * 0x148;
                    break;
                }
            camada += i * 0x148;
            break;
        }
    if (ok && camada && camadas > 0) {
        fan_quadro *q = &s.param[frame % FRAME_SLOTS];
        q->quadro = frame;
        q->arg = (int64_t)arg;
        q->previsto = s.slot[frame % FRAME_SLOTS].time;
        q->imagem = (int)buffer;
        memcpy(q->tan, camada + 0x48, 32);
        memcpy(q->pos, camada + 0x68, 12);
        memcpy(q->quat, camada + 0x74, 16);
        memset(q->tan2, 0, sizeof q->tan2);
        q->num_mundo = camada[0x04];
        q->num_cima = cima ? cima[0x04] : 0xff;
        q->plana = plana != NULL;
        if (plana) {                 /* a tela plana fica parada no ar, como no PS VR2: 16:9, +-35 graus de largura (com 42 as pontas
                                      * passavam da vista do lado do nariz: o Quest 3 ve ~40 ali, e um canto aparecia num olho so), virada
                                      * para a frente do centro (centralizar a traz de volta); so a posicao segue a cabeca */
            float campo[4] = {0.7f, 0.7f, 0.394f, 0.394f};
            uint32_t tam[2];         /* registered images: the size stands here, where otherwise the texture's address is */
            memcpy(tam, plana + 0x08, 8);
            if (tam[0] >= 64 && tam[0] <= 8192 && tam[1] >= 64 && tam[1] <= 8192) {
                campo[2] = campo[3] = 0.7f * (float)tam[1] / (float)tam[0];
                if (campo[2] > 1.0f) campo[2] = campo[3] = 1.0f;
            }
            fan_pose p;
            fan_pose_at(q->previsto, &p);
            memcpy(q->tan[0], campo, 16);
            memcpy(q->tan[1], campo, 16);
            memcpy(q->pos, p.pos, 12);
            static const float frente[4] = {0.0f, 0.0f, 0.0f, 1.0f};
            memcpy(q->quat, frente, 16);
            memcpy(q->t_plana, plana + 0x08, 32);
            q->num_mundo = 0;
            static int dito;
            if (!dito++) {
                uint32_t n[20];
                memcpy(n, plana, sizeof n);
                fan_host_log("[falso] tela plana (camada 0x12): textura %08x %08x %08x %08x, %ux%u", n[2], n[3], n[4], n[5], n[14], n[15]);
            }
        }
        {   /* quantas camadas o jogo manda: muda entre telas (aviso, menu, jogo) */
            static int antes = -1, ditos;
            const int agora = (int)q->num_mundo << 8 | q->num_cima;
            if (agora != antes && ditos++ < 30)
                fan_host_log("[falso] quadro %llu: %d camadas; mundo e a %u, de cima %s%u", (unsigned long long)frame, camadas,
                             q->num_mundo, cima ? "e a " : "nenhuma ", cima ? q->num_cima : 0u);
            antes = agora;
        }
        if (cima) {
            memcpy(q->tan2, cima + 0x48, 32);
            static int dito;
            if (!dito++) {          /* o que cada camada diz de si (formato do Ghost VR, ps4/agent/vr2.c) */
                for (int c = 0; c < 2; c++) {
                    const uint8_t *cc = c ? cima : camada;
                    float tn[8];
                    uint32_t u[4];
                    memcpy(tn, cc + 0x48, 32);
                    memcpy(&u[0], cc + 0x04, 4);
                    memcpy(&u[1], cc + 0x98, 4);
                    u[2] = cc[0x9c];
                    fan_host_log("[falso] camada %d: numero %u, prioridade %u, sem pose %u, campo %.3f %.3f %.3f %.3f / %.3f %.3f %.3f %.3f",
                                 c, u[0], u[1], u[2], (double)tn[0], (double)tn[1], (double)tn[2], (double)tn[3],
                                 (double)tn[4], (double)tn[5], (double)tn[6], (double)tn[7]);
                }
            }
        }
        for (int c = 0; c < 2; c++) {
            const uint8_t *cc = c ? cima : camada;
            float (*rec)[4] = c ? q->recorte2 : q->recorte;
            uint32_t n[18];          /* 2..5 tamanhos das texturas; 10..17 os recortes: l, a, x, y */
            if (cc && !plana)
                memcpy(n, cc, sizeof n);
            else
                memset(n, 0, sizeof n);
            {   /* diagnostico: o tamanho que o jogo diz ter desenhado (muda com a resolucao dinamica; 1x1 = "pausa") */
                static uint32_t antes[2][4];
                static int ditos;
                const uint32_t agora[4] = {n[2], n[3], n[10], n[11]};
                if (memcmp(agora, antes[c], sizeof agora) && ditos < 60) {
                    ditos++;
                    fan_host_log("[falso] quadro %llu imagem %u: camada %s textura %ux%u, desenhado %ux%u", (unsigned long long)frame,
                                 buffer, c ? "de cima" : "do mundo", n[2], n[3], n[10], n[11]);
                }
                memcpy(antes[c], agora, sizeof agora);
            }
            for (int e = 0; e < 2; e++) {
                const float w = (float)n[2 + 2 * e], h = (float)n[3 + 2 * e];
                const uint32_t *r = n + 10 + 4 * e;
                const int ok_r = n[2 + 2 * e] && n[3 + 2 * e] && r[0] && r[1];
                rec[e][0] = ok_r ? (float)r[2] / w : 0;
                rec[e][1] = ok_r ? (float)r[3] / h : 0;
                rec[e][2] = ok_r ? (float)r[0] / w : 1;
                rec[e][3] = ok_r ? (float)r[1] / h : 1;
            }
        }
    }
    /* O painel plano (camada 0x11): um retangulo com textura propria parado na frente do rosto (telas de carregamento,
     * avisos, escurecimentos). O formato vem de como o Synapse a preenche (o proprio jogo, a partir do painel do OpenXR
     * dele; so aceita os presos a vista): +0x04 qual registrada, +0x08 textura l, a, +0x20 recorte l, a, x, y,
     * +0x34 largura e altura em metros, +0x3c posicao x, y, z, +0x48 giro. Vai pelo caminho da camada de cima: de
     * cada olho, o painel ocupa um "campo de visao" (as tangentes das bordas), como uma segunda camada de mundo.
     * So um por quadro (o ultimo e o que fica por cima); com o painel de lado o desenho sai reto (aproximado). */
    if (ok && camada && camadas > 0 && !plana) {
        fan_quadro *q = &s.param[frame % FRAME_SLOTS];
        const uint8_t *todas, *painel = NULL;
        memcpy(&todas, param, sizeof todas);
        for (int i = 0; i < camadas && i < 8; i++)
            if (todas[i * 0x148] == 0x11)
                painel = todas + i * 0x148;
        q->painel = q->aviso = 0;
        /* com camada de cima (o HITMAN manda as tres), o painel vai por cima dela: aviso, tan3 e recorte3 */
        float (*ta)[4] = cima ? q->tan3 : q->tan2, (*re)[4] = cima ? q->recorte3 : q->recorte2;
        if (painel) {
            uint32_t u[12];              /* 1 numero, 2..3 textura, 8..11 recorte */
            float f[9];                  /* largura, altura, x, y, z, giro x y z w */
            memcpy(u, painel, sizeof u);
            memcpy(f, painel + 0x34, sizeof f);
            const float d = -f[4];
            static int ditos;
            if (ditos < 6) {
                ditos++;
                fan_host_log("[falso] painel (camada 0x11): numero %u, textura %ux%u, recorte %ux%u em %u,%u, modo %u, %.2f x %.2f m em "
                             "%.2f %.2f %.2f, giro %.3f %.3f %.3f %.3f", u[1], u[2], u[3], u[8], u[9], u[10], u[11], painel[0x30],
                             (double)f[0], (double)f[1], (double)f[2], (double)f[3], (double)f[4], (double)f[5], (double)f[6],
                             (double)f[7], (double)f[8]);
            }
            if (d > 0.05f && d < 100.0f && f[0] > 0.01f && f[1] > 0.01f && u[2] && u[3] && u[8] && u[9]) {
                for (int e = 0; e < 2; e++) {
                    const float ex = e ? 0.0315f : -0.0315f;     /* o olho, a meio caminho entre os dois para cada lado */
                    ta[e][0] = (ex - (f[2] - f[0] * 0.5f)) / d;
                    ta[e][1] = ((f[2] + f[0] * 0.5f) - ex) / d;
                    ta[e][2] = (f[3] + f[1] * 0.5f) / d;
                    ta[e][3] = -(f[3] - f[1] * 0.5f) / d;
                    re[e][0] = (float)u[10] / (float)u[2];
                    re[e][1] = (float)u[11] / (float)u[3];
                    re[e][2] = (float)u[8] / (float)u[2];
                    re[e][3] = (float)u[9] / (float)u[3];
                }
                /* +0x30, do proprio jogo: 1 = cor ja multiplicada pelo alfa, 0 = cor inteira, 2 = sem transparencia */
                const uint8_t alfa = painel[0x30] == 1 ? 1 : painel[0x30] == 0 ? 2 : 3;
                if (cima)
                    q->num_aviso = (uint8_t)u[1], q->aviso = alfa;
                else
                    q->num_cima = (uint8_t)u[1], q->painel = alfa;
            }
        }
    } else if (ok && camada && camadas > 0)
        s.param[frame % FRAME_SLOTS].painel = s.param[frame % FRAME_SLOTS].aviso = 0;
    pthread_mutex_unlock(&s_lock);
    return ok ? 0 : refuse("SetParam: quadro que nao foi comecado");
}

int fan_sceHmd2ReprojectionSetRenderConfig(uint64_t half_rate, uint64_t r0, uint64_t r1)
{
    (void)r0; (void)r1;
#if FAN_FRAME_US_PADRAO < 16667u
    /* O jogo escolhe: meia taxa (bit 0) = 60 Hz, que o Quest mostra a 120 com a correcao do giro, como o PS VR2;
     * taxa cheia = o nosso padrao (90). */
    if (fan_sempre_60)
        half_rate |= 1;
    const unsigned quer = (half_rate & 1) ? 16667u : FAN_FRAME_US_PADRAO;
    if (quer != fan_frame_us || !__atomic_exchange_n(&s_disse_ritmo, 1, __ATOMIC_RELAXED))
        fan_host_log("cadencia: o jogo pede %s -> ritmo %.0f Hz", (half_rate & 1) ? "meia taxa (60 com reprojecao)" : "taxa cheia",
                     1e6 / quer);
    fan_frame_us = quer;
    return 0;
#else
    fan_host_log("cadencia: SetRenderConfig meia taxa %llu, retorno %x", (unsigned long long)half_rate, half_rate ? 0 : (unsigned)FAN_ERROR);
    return half_rate ? 0 : FAN_ERROR;        /* taxa cheia (120) nao: ficamos em 60 */
#endif
}

/* O espelho do sistema na TV nao existe aqui: quem usa desenha a TV. */
/* Tamanhos e estado como o Othervisor responde (bps2414, GPL-3.0-or-later). Sem resposta, o jogo lia o nosso codigo
 * de erro como tamanho e pedia mais de 2 GB de memoria. */
fan_size_align fan_sceHmd2ReprojectionQuerySeeThroughBufferSizeAlign(void)
{
    FIRST("QuerySeeThroughBufferSizeAlign");
    return (fan_size_align){0x1106000, 0x100};
}
int fan_sceHmd2ReprojectionGetStatus(void *status)
{
    FIRST("ReprojectionGetStatus");
    if (!status)
        return (int)0x8A720008;
    uint8_t r[0x68] = {0};
    const uint64_t agora = fan_host_now_us();
    for (int i = 0; i < 4; i++) {
        const uint64_t t = agora + (uint64_t)i * 3000u;
        memcpy(r + 0x28 + i * 8, &t, 8);
    }
    memcpy(status, r, sizeof r);
    return 0;
}

/* -- A janela "ligue o PS VR2" do sistema (libSceVrSetupDialog) -----------------
 * O jogo a abre quando a pessoa escolhe jogar em VR. A verdadeira espera um PS VR2 e nunca termina. A nossa termina na
 * hora, com "tudo certo". O comportamento e os codigos sao do Othervisor (bps2414, GPL-3.0-or-later). */
enum { JAN_NADA, JAN_PRONTA, JAN_ABERTA, JAN_TERMINOU };
static int s_janela;
int fan_sceVrSetupDialogInitialize(void)
{
    int nada = JAN_NADA;
    const int ok = __atomic_compare_exchange_n(&s_janela, &nada, JAN_PRONTA, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    fan_host_log("janela do PS VR2: o jogo a preparou");
    return ok ? 0 : (int)0x8A7C0002;
}
int fan_sceVrSetupDialogTerminate(void)
{
    return __atomic_exchange_n(&s_janela, JAN_NADA, __ATOMIC_ACQ_REL) == JAN_NADA ? (int)0x8A7C0001 : 0;
}
int fan_sceVrSetupDialogOpen(const void *param)
{
    if (__atomic_load_n(&s_janela, __ATOMIC_ACQUIRE) == JAN_NADA)
        return (int)0x8A7C0001;
    if (!param)
        return (int)0x8A7C0003;
    __atomic_store_n(&s_janela, JAN_TERMINOU, __ATOMIC_RELEASE);
    fan_host_log("janela do PS VR2: o jogo a abriu; respondida com tudo certo");
    return 0;
}
int fan_sceVrSetupDialogClose(void)
{
    return __atomic_load_n(&s_janela, __ATOMIC_ACQUIRE) == JAN_NADA ? (int)0x8A7C0001 : 0;
}
int fan_sceVrSetupDialogUpdateStatus(void) { return __atomic_load_n(&s_janela, __ATOMIC_ACQUIRE); }
int fan_sceVrSetupDialogGetStatus(void) { return __atomic_load_n(&s_janela, __ATOMIC_ACQUIRE); }
int fan_sceVrSetupDialogGetResult(int32_t *resultado)
{
    if (!resultado)
        return (int)0x8A7C0003;
    if (__atomic_load_n(&s_janela, __ATOMIC_ACQUIRE) != JAN_TERMINOU) {
        *resultado = 1;                  /* a pessoa desistiu */
        return (int)0x8A7C0005;
    }
    *resultado = 0;
    return 0;
}

fan_size_align fan_sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign(void) { return (fan_size_align){0x10000, 0x10000}; }
fan_size_align fan_sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign(void) { return (fan_size_align){0x10000, 0x10000}; }
int fan_sceHmd2ReprojectionSetMirroringOption(const void *opt) { (void)opt; FIRST("SetMirroringOption"); return 0; }
int fan_sceHmd2ReprojectionEnableMirroring(const void *param) { (void)param; FIRST("EnableMirroring: recusado"); return FAN_ERROR; }
int fan_sceHmd2ReprojectionDisableMirroring(void) { return 0; }

/* -- libSceVrTracker2 ------------------------------------------------------- */
int fan_sceVrTracker2QueryMemory(const void *param, void *out)
{
    (void)param;
    FIRST("VrTracker2QueryMemory: 1 MiB");
    if (!out)
        return refuse("QueryMemory: ponteiro nulo");
    uint32_t *o = out;
    o[1] = 1u << 20;
    o[2] = 0x10000;
    return 0;
}

/* A palavra 13 do pedido (0x48 bytes no plugin do Unity) ja escolhe a referencia, sem o jogo chamar SetCoordinateSystem.
 * Achado do Othervisor, de bps2414 (GPL-3.0-or-later, github.com/bps2414/othervisor, ps5/libraries/vrtracker2.c). */
int fan_sceVrTracker2Initialize(const void *param)
{
    uint32_t w[14] = {0};
    if (param) {
        memcpy(w, param, 4);
        if (w[0] >= sizeof w && w[0] <= 0x100)
            memcpy(w, param, sizeof w);
    }
    fan_host_log("[fantasma] VrTracker2Initialize tam 0x%x, palavra 1=%u 12=%u, referencia %u%s", w[0], w[1], w[12], w[13],
                 w[13] == 1 ? " (altura a partir dos olhos)" : "");
    if (w[13] == 1)
        fan_coordenadas = 1;
    return 0;
}
int fan_sceVrTracker2Finalize(void) { FIRST("VrTracker2Finalize"); return 0; }

/* 0 = o chao sob a cabeca, 1 = os olhos de quem centralizou, 2 = a sala. O plugin do Unity trata a 1 como "aparelho" e a
 * 0 e a 2 como "chao" (psvr2.prx, QueryTrackingOriginMode), e o Othervisor (bps2414, GPL-3.0-or-later) diz o mesmo. Antes a
 * altura vinha sempre do chao: num jogo sentado, a cabeca aparecia mais de 1 m acima do lugar. */
int fan_sceVrTracker2SetCoordinateSystem(int qual)
{
    if (qual < 0 || qual > 2)
        return (int)0x8A740006;
    if (qual != fan_coordenadas)
        fan_host_log("[fantasma] VrTracker2SetCoordinateSystem %d%s", qual, qual == 1 ? ": altura a partir dos olhos" : "");
    fan_coordenadas = qual;
    return 0;
}
int fan_sceVrTracker2GetCoordinateSystem(int *qual)
{
    FIRST("VrTracker2GetCoordinateSystem");
    if (!qual)
        return refuse("GetCoordinateSystem: ponteiro nulo");
    *qual = fan_coordenadas;
    return 0;
}
/* Onde fica a origem de outra referencia, vista da atual: +0 posicao, +0x10 giro (0x40 bytes). Do Othervisor. */
int fan_sceVrTracker2LocateCoordinateSystem(int qual, void *pose)
{
    FIRST("VrTracker2LocateCoordinateSystem %d", qual);
    if (qual < 0 || qual > 2 || !pose)
        return (int)0x8A740006;
    float p[16] = {0};
    p[1] = ((qual == 1) - (fan_coordenadas == 1)) * fan_altura_olhos;
    p[7] = 1;
    memcpy(pose, p, sizeof p);
    return 0;
}
/* Quem joga sentado nao tem contorno: o erro que o proprio sistema usa para isso (codigo do Othervisor, bps2414,
 * GPL-3.0-or-later), que os jogos esperam, no lugar da nossa recusa generica. O limite de verdade e o do Quest. */
int fan_sceVrTracker2GetPlayAreaBoundaryGeometry(void *contorno) { (void)contorno; FIRST("contorno da area: nenhum"); return (int)0x8A740021; }
int fan_sceVrTracker2GetPlayAreaOrientedBoundingBox(void *caixa) { (void)caixa; FIRST("caixa da area: nenhuma"); return (int)0x8A740021; }

int fan_sceVrTracker2RegisterDevice(int type, int handle)
{
    static int ditos;
    if (ditos < 8 && __atomic_fetch_add(&ditos, 1, __ATOMIC_RELAXED) < 8)
        fan_host_log("[fantasma] VrTracker2RegisterDevice tipo %d aparelho 0x%x", type, (unsigned)handle);
    /* 0 a cabeca, 1 o controle direito, 2 o esquerdo */
    if ((type == 0 && handle == FAN_HMD_HANDLE) || (type == 1 && handle == FAN_PAD_HANDLE + 1) ||
        (type == 2 && handle == FAN_PAD_HANDLE))
        return 0;
    return refuse("RegisterDevice: aparelho desconhecido");
}

int fan_sceVrTracker2UnregisterDevice(int handle) { (void)handle; FIRST("VrTracker2UnregisterDevice"); return 0; }

/* O comeco do resultado, como o No Man's Sky o le: 0 o aparelho, 8 quantas vezes recentrou, 0xc e
 * 0x18 = 1 quando rastreado, 0x10 e 0x58 os instantes. O 4 e o que o PS5VR olha. 0x1c e 0x20 sao a
 * qualidade da posicao e do giro: o plugin do Unity so usa a pose do controle com 6 ou 9, e a da
 * cabeca com 9 (lido no psvr2.prx do Beat Saber). */
static uint32_t s_centro;
static void rastreio(uint8_t *r, int32_t handle, uint32_t vale, uint64_t time)
{
    if (!time)                       /* pedido "agora" (instante 0): a resposta leva o instante de verdade, nunca 0 */
        time = fan_host_now_us();
    const uint32_t centro = __atomic_load_n(&s_centro, __ATOMIC_RELAXED);
    memcpy(r + 0x08, &centro, 4);
    memcpy(r, &handle, 4);
    memcpy(r + 0x04, &vale, 4);
    memcpy(r + 0x0c, &vale, 4);
    memcpy(r + 0x10, &time, 8);
    memcpy(r + 0x18, &vale, 4);
    const uint32_t qualidade = vale ? 9 : 0;
    memcpy(r + 0x1c, &qualidade, 4);
    memcpy(r + 0x20, &qualidade, 4);
    memcpy(r + 0x58, &time, 8);
}

int fan_sceVrTracker2GetResult(const void *param, void *result)
{
    FIRST("VrTracker2GetResult");
    if (!param || !result)
        return refuse("GetResult: ponteiro nulo");
    uint32_t size;
    int32_t handle;
    uint64_t time;
    memcpy(&size, param, 4);
    memcpy(&handle, (const uint8_t *)param + 4, 4);
    memcpy(&time, (const uint8_t *)param + 0x10, 8);
    if (size != 0x20 && size != 0x30)     /* 0x30: o No Man's Sky; o comeco e igual, 0x20 = o quadro */
        return refuse("GetResult: o parametro nao tem 0x20 nem 0x30 bytes");
    {   /* diagnostico: o que mais o jogo pede (palavras 2, 3, 6, 7 do pedido) e quao longe no tempo, por aparelho */
        static uint32_t vistos[16][5];
        static int nvistos;
        uint32_t w[8];
        memcpy(w, param, 0x20);
        const uint64_t agora = fan_host_now_us();
        const int64_t adiante = (int64_t)(time - agora) / 1000;
        const uint32_t k[5] = {(uint32_t)handle, w[2], w[3], w[6], w[7]};
        int novo = 1;
        for (int i = 0; i < nvistos; i++)
            if (!memcmp(vistos[i], k, sizeof k)) { novo = 0; break; }
        if (novo && nvistos < 16) {
            memcpy(vistos[nvistos++], k, sizeof k);
            fan_host_log("pedido de pose: aparelho 0x%x tam 0x%x, palavras 2=0x%x 3=0x%x 6=0x%x 7=0x%x, instante %+lld ms", (unsigned)handle,
                         size, w[2], w[3], w[6], w[7], (long long)adiante);
        }
    }
    if (handle == FAN_PAD_HANDLE || handle == FAN_PAD_HANDLE + 1) {
        fan_controle c;
        fan_controle_at(handle - FAN_PAD_HANDLE, time, &c);
        uint8_t *r = result;
        memset(r, 0, 0xa0);          /* o menor espaco que um app reserva para um controle */
        rastreio(r, handle, c.conectado && c.rastreado, time);
        memcpy(r + 0x60, c.pos, 12);
        memcpy(r + 0x70, c.quat, 16);
        memcpy(r + 0x80, c.lin_vel, 12);
        memcpy(r + 0x90, c.ang_vel, 12);
        return 0;
    }
    if (handle != FAN_HMD_HANDLE)
        return refuse("GetResult: aparelho desconhecido");
    fan_pose p;
    fan_pose_at(time, &p);
    if (__atomic_exchange_n(&s_centro, p.centro, __ATOMIC_RELAXED) != p.centro)
        fan_host_log("[fantasma] centralizado %u", p.centro);
    {   /* diagnostico do "OUT OF BOUNDS" do Horizon: onde o jogo ve a cabeca e as maos, 1 vez por segundo */
        static uint64_t disse;
        const uint64_t agora = fan_host_now_us();
        if (agora - disse >= 1000000) {
            disse = agora;
            fan_controle m[2];
            fan_controle_at(0, 0, &m[0]);
            fan_controle_at(1, 0, &m[1]);
            fan_host_log("lugar: cabeca %.2f %.2f %.2f giro %.2f %.2f %.2f %.2f; mao esq %.2f %.2f %.2f (%d); mao dir %.2f %.2f %.2f (%d)",
                         (double)p.pos[0], (double)p.pos[1], (double)p.pos[2], (double)p.quat[0], (double)p.quat[1],
                         (double)p.quat[2], (double)p.quat[3], (double)m[0].pos[0], (double)m[0].pos[1], (double)m[0].pos[2],
                         m[0].rastreado, (double)m[1].pos[0], (double)m[1].pos[1], (double)m[1].pos[2], m[1].rastreado);
        }
    }
    uint8_t *r = result;
    /* A resposta da cabeca tem 0x1a8 bytes no pedido de 0x30: o Horizon Call of the Mountain reserva exatamente isso
     * (eboot 0x4b7f030, resposta em rbp-0x208, pedido em rbp-0x60), sem limpar antes, e tira a POSICAO da cabeca de
     * +0x120 e o giro de +0x130. Preenchida so ate +0x100, ele usava o que houvesse na pilha. O conteudo de +0x120 e
     * +0x160 (a mesma pose da cabeca) e o tamanho vem do Othervisor, de bps2414 (GPL-3.0-or-later,
     * github.com/bps2414/othervisor, ps5/libraries/vrtracker2.c e stream_pose.c). */
    const int inteira = size == 0x30;
    memset(r, 0, inteira ? 0x1a8 : 0x100);
    rastreio(r, handle, 1, time);
    memcpy(r + 0x60, p.pos, 12);
    memcpy(r + 0x70, p.quat, 16);
    memcpy(r + 0x80, p.lin_vel, 12);
    memcpy(r + 0x90, p.ang_vel, 12);
    memcpy(r + 0xa0, p.eye_pos[0], 12);
    memcpy(r + 0xb0, p.eye_quat[0], 16);
    memcpy(r + 0xe0, p.eye_pos[1], 12);
    memcpy(r + 0xf0, p.eye_quat[1], 16);
    if (inteira) {
        memcpy(r + 0x120, p.pos, 12);
        memcpy(r + 0x130, p.quat, 16);
        memcpy(r + 0x160, p.pos, 12);
        memcpy(r + 0x170, p.quat, 16);
    }
    pthread_mutex_lock(&s_lock);
    s.st.poses++;
    pthread_mutex_unlock(&s_lock);
    return 0;
}

/* -- libScePad: os controles Sense ------------------------------------------ */
int fan_scePadOpen(int user, int type, int index, const void *param)
{
    (void)user; (void)param;
    FIRST("PadOpen tipo %d indice %d", type, index);
    if ((type != 3 && type != 4) || index != 0)
        return refuse("PadOpen: so os controles 3 (esquerdo) e 4 (direito)");
    return FAN_PAD_HANDLE + (type - 3);
}

static int lado_de(int handle) { return handle == FAN_PAD_HANDLE ? 0 : handle == FAN_PAD_HANDLE + 1 ? 1 : -1; }

/* O giro e os sensores de um controle, como o Sense os da (Othervisor, de bps2414, GPL-3.0-or-later,
 * github.com/bps2414/othervisor, ps5/libraries/hooks.c e stream_pad.c): aceleracao (1 g para cima, visto do controle),
 * velocidade de giro (idem) e a orientacao. Sem eles o jogo via um controle caido e sem giro. */
static void sensores(const fan_controle *c, uint8_t *acel, uint8_t *vel, uint8_t *giro)
{
    const float volta[4] = {-c->quat[0], -c->quat[1], -c->quat[2], c->quat[3]}, cima[3] = {0, 1, 0};
    float a[3], g[3];
    fan_qrot(volta, cima, a);
    fan_qrot(volta, c->ang_vel, g);
    memcpy(acel, a, 12);
    memcpy(vel, g, 12);
    memcpy(giro, c->quat, 16);
}
/* quanto o dedo esta perto: 255 no gatilho ou no aperto encostado */
static uint8_t perto(const fan_controle *c, uint32_t bits) { return c->gatilho && (bits & (FAN_BT_L2 | FAN_BT_R2)) ? 255 : (c->toques | c->botoes) & bits ? 255 : 0; }

/* 0x68 bytes: 0 botoes, 4 e 5 analogico, 8 e 9 gatilhos, 0xc toques, 0x40 ligado */
int fan_scePadVrControllerReadState(int handle, void *state)
{
    FIRST("PadVrControllerReadState");
    const int lado = lado_de(handle);
    if (lado < 0 || !state)
        return refuse("ReadState: handle ou ponteiro");
    fan_controle c;
    fan_controle_at(lado, 0, &c);
    uint8_t *r = state;
    memset(r, 0, 0x68);
    memcpy(r, &c.botoes, 4);
    r[4] = c.stick[0];
    r[5] = c.stick[1];
    r[8 + lado] = c.gatilho;
    memcpy(r + 0x0c, &c.toques, 4);
    r[0x40] = c.conectado != 0;
    {   /* diagnostico: que botoes o jogo recebe, e quando (Horizon: um botao errado no aviso deixava tudo preto) */
        static uint32_t antes[2], ditos;
        if (c.botoes != antes[lado] && ditos < 300) {
            ditos++;
            fan_host_log("botoes: %s 0x%x -> 0x%x (ligado %d)", lado ? "direito" : "esquerdo", antes[lado], c.botoes, c.conectado);
        }
        antes[lado] = c.botoes;
    }
    return 0;
}

/* Os dois controles de uma vez, 0x80 bytes: 0 botoes dos dois juntos, 4 e 5 analogico esquerdo, 8 e 9 o direito,
 * 0xc e 0xd gatilhos, 0x10 toques, 0x70 e 0x71 ligados. Tirado de como o HITMAN World of Assassination le a resposta
 * (eboot 01.038: a chamada em 0xf17996, com o buffer em +0x360 e o proximo em +0x3e0; "ligados" em 0xf178ae). */
int fan_scePadVrControllerReadCombinedState(int esq, int dir, void *state)
{
    FIRST("PadVrControllerReadCombinedState");
    if (lado_de(esq) != 0 || lado_de(dir) != 1 || !state)
        return refuse("ReadCombinedState: handles ou ponteiro");
    fan_controle c[2];
    uint8_t *r = state;
    memset(r, 0, 0x80);
    for (int i = 0; i < 2; i++) {
        fan_controle_at(i, 0, &c[i]);
        r[4 + 4 * i] = c[i].stick[0];
        r[5 + 4 * i] = c[i].stick[1];
        r[0x0c + i] = c[i].gatilho;
        r[0x14 + i] = perto(&c[i], i ? FAN_BT_R2 : FAN_BT_L2);
        r[0x16 + i] = perto(&c[i], i ? FAN_BT_R1 : FAN_BT_L1);
        sensores(&c[i], r + 0x18 + 12 * i, r + 0x30 + 12 * i, r + 0x48 + 16 * i);
        r[0x70 + i] = r[0x72 + i] = c[i].conectado != 0;
    }
    const uint64_t agora_us = fan_host_now_us();
    memcpy(r + 0x68, &agora_us, 8);
    const uint32_t botoes = c[0].botoes | c[1].botoes, toques = c[0].toques | c[1].toques | botoes;   /* quem aperta encosta */
    memcpy(r, &botoes, 4);
    memcpy(r + 0x10, &toques, 4);
    {
        static uint32_t antes, ditos;
        const uint32_t agora = botoes | (uint32_t)(r[0x70] | r[0x71] << 1) << 30;
        if (__atomic_exchange_n(&antes, agora, __ATOMIC_RELAXED) != agora && __atomic_fetch_add(&ditos, 1, __ATOMIC_RELAXED) < 300)
            fan_host_log("botoes: os dois 0x%x (ligados: esquerdo %d, direito %d) analogicos %d %d / %d %d", botoes, r[0x70], r[0x71], r[4], r[5], r[8], r[9]);
    }
    return 0;
}

/* O byte 7 = ligado; so os 8 primeiros sao conhecidos */
int fan_scePadVrControllerGetDeviceInformation(int handle, void *info)
{
    FIRST("PadVrControllerGetDeviceInformation");
    const int lado = lado_de(handle);
    if (lado < 0 || !info)
        return refuse("PadVrControllerGetDeviceInformation: handle ou ponteiro");
    fan_controle c;
    fan_controle_at(lado, 0, &c);
    uint8_t *b = info;
    memset(b, 0, 8);
    b[7] = c.conectado != 0;
    return 0;
}

int fan_scePadVrControllerSetVibrationMode(int handle, int mode)
{
    FIRST("PadVrControllerSetVibrationMode %d", mode);
    static int ditos;
    if (__atomic_load_n(&ditos, __ATOMIC_RELAXED) < 20 && __atomic_add_fetch(&ditos, 1, __ATOMIC_RELAXED) <= 20)
        fan_host_log("vibracao: modo %d no controle 0x%x", mode, (unsigned)handle);
    return lado_de(handle) < 0 ? refuse("SetVibrationMode: handle") : 0;
}

int fan_scePadVrControllerSetVibration(int handle, uint8_t forca)
{
    FIRST("PadVrControllerSetVibration %d", forca);
    const int lado = lado_de(handle);
    if (lado < 0)
        return refuse("SetVibration: handle");
    pthread_mutex_lock(&s_lock);
    /* how the game uses it, now and then in the log: calls, changes and the strength */
    static unsigned vezes[2], mudou[2], ditos;
    const uint64_t agora = fan_host_now_us();
    static uint64_t dito[2];
    vezes[lado]++;
    mudou[lado] += s_vibra[lado] != forca;
    const unsigned v = vezes[lado], mu = mudou[lado];
    const int diz = forca && agora - dito[lado] > 5000000 && ditos < 60;
    if (diz)
        ditos++, dito[lado] = agora, vezes[lado] = mudou[lado] = 0;
    s_vibra_quando[lado] = agora;
    s_vibra[lado] = forca;
    if (forca > s_vibra_pico[lado])
        s_vibra_pico[lado] = forca;
    pthread_mutex_unlock(&s_lock);
    if (diz)
        fan_host_log("vibracao: lado %d forca %d, %u pedidos e %u mudancas desde a ultima linha", lado, forca, v, mu);
    return 0;
}

/* -- VideoOut, porta 32 ----------------------------------------------------- */
int fan_sceVideoOutOpen(int user_id, int bus_type, int index, const void *param)
{
    (void)user_id; (void)index; (void)param;
    FIRST("VideoOutOpen porta %d", bus_type);
    if (bus_type != 32)
        return refuse("VideoOutOpen: so a porta 32 e falsa");
    pthread_mutex_lock(&s_lock);
    s.st.vo_open = 1;
    pthread_mutex_unlock(&s_lock);
    return FAN_VO_HANDLE;
}

int fan_sceVideoOutClose(int handle)
{
    FIRST("VideoOutClose");
    if (handle != FAN_VO_HANDLE)
        return refuse("VideoOutClose: handle");
    pthread_mutex_lock(&s_lock);
    s.st.vo_open = 0;
    s.st.last_buffer = -1;
    pthread_mutex_unlock(&s_lock);
    return 0;
}

void fan_sceVideoOutSetBufferAttribute2(void *attr, uint64_t format, uint32_t tiling, uint32_t width,
                                        uint32_t height, uint64_t option, uint32_t r0, uint64_t r1)
{
    (void)attr; (void)format; (void)tiling; (void)option; (void)r0; (void)r1;
    FIRST("VideoOutSetBufferAttribute2 %ux%u", width, height);
}

int fan_sceVideoOutRegisterBuffers2(int handle, int set_index, int start_index, void *buffers,
                                    int count, void *attr, int category, void *option)
{
    (void)set_index; (void)attr; (void)category; (void)option;
    FIRST("VideoOutRegisterBuffers2: %d imagens a partir da %d", count, start_index);
    if (handle != FAN_VO_HANDLE || !buffers || count < 1 || start_index < 0)
        return refuse("RegisterBuffers2");
    pthread_mutex_lock(&s_lock);
    if (s.registered < start_index + count)
        s.registered = start_index + count;
    pthread_mutex_unlock(&s_lock);
    return 0;
}

int fan_sceVideoOutUnregisterBuffers(int handle, int set_index)
{
    (void)set_index;
    FIRST("VideoOutUnregisterBuffers");
    if (handle != FAN_VO_HANDLE)
        return refuse("UnregisterBuffers: handle");
    pthread_mutex_lock(&s_lock);
    s.registered = 0;
    s.st.last_buffer = -1;
    pthread_mutex_unlock(&s_lock);
    return 0;
}

int fan_sceVideoOutSubmitFlip(int handle, int index, int flip_mode, int64_t flip_arg)
{
    (void)flip_mode;
    FIRST("VideoOutSubmitFlip imagem %d quadro %lld", index, (long long)flip_arg);
    pthread_mutex_lock(&s_lock);
    const int ok = handle == FAN_VO_HANDLE && index >= 0 && index < s.registered;
    if (ok) {
        s.st.last_buffer = index;
        s.st.submitted++;
        const fan_quadro *q, *achou = NULL;
        for (q = s.param; q < s.param + FRAME_SLOTS; q++)
            if (q->quadro && q->arg == flip_arg && q->imagem == index && (!achou || q->quadro > achou->quadro))
                achou = q;
        if (!achou)                  /* o jogo usa outro numero no flip: o ultimo desta imagem */
            for (q = s.param; q < s.param + FRAME_SLOTS; q++)
                if (q->quadro && q->imagem == index && (!achou || q->quadro > achou->quadro))
                    achou = q;
        if (achou)
            s.ultimo = *achou;
    }
    pthread_mutex_unlock(&s_lock);
    return ok ? 0 : refuse("SubmitFlip: handle ou imagem");
}

int fan_sceVideoOutConfigureOutput(int handle, uint64_t mode, const void *options, const void *r0,
                                   uint64_t r1)
{
    (void)options; (void)r0; (void)r1;
    FIRST("VideoOutConfigureOutput 0x%llx", (unsigned long long)mode);
    return handle == FAN_VO_HANDLE ? 0 : refuse("ConfigureOutput: handle");
}
