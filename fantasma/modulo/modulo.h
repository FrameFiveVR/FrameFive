/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md */
#pragma once
#include "../src/cabeca.h"
#include "comum.h"

#include <poll.h>
#include <pthread.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>

/* As funcoes verdadeiras que o modulo chama. O residente acha cada uma pelo
 * nome na biblioteca; as que ainda nao estao no jogo ficam NULL ate chegarem. */
/* o chip de video (chip.c): as bibliotecas dele so entram no jogo quando chip.c as carrega */
#define REAIS_CHIP(X) \
    X(SceResourceArbitrator, int, sceResourceArbitratorSetCallback, (uint32_t, void (*)(uint32_t, uint32_t, void *), void *)) \
    X(SceResourceArbitrator, int, sceResourceArbitratorClearCallback, (uint32_t)) \
    X(SceResourceArbitrator, int, sceResourceArbitratorChangeState, (uint32_t, const char *, uint64_t, uint32_t)) \
    X(SceVenc, int, sceVencQueryPreset, (void *, void *, void *)) \
    X(SceVenc, int, sceVencQueryHeader, (void *, void *)) \
    X(SceVenc, int, sceVencQueryMemorySize, (void *, void *)) \
    X(SceVenc, int, sceVencCreateEncoder, (void *, void *, void **)) \
    X(SceVenc, int, sceVencDeleteEncoder, (void *)) \
    X(SceVenc, int, sceVencStartEncode, (void *, void *)) \
    X(SceVenc, int, sceVencStopEncode, (void *)) \
    X(SceVenc, int, sceVencMapMemory, (void *, void *)) \
    X(SceVenc, int, sceVencUnmapMemory, (void *, void *)) \
    X(SceVenc, int, sceVencSetDecodedFrame, (void *, void *)) \
    X(SceVenc, int, sceVencGetCoded, (void *, void *)) \
    X(SceVenc, int, sceVencGetConfig, (void *, void *)) \
    X(SceVenc, int, sceVencSetConfig, (void *, void *))
#define REAIS(X)                                                                                              \
    X(kernel, uint64_t, sceKernelGetProcessTime, (void))                                                      \
    X(kernel, int, sceKernelUsleep, (unsigned))                                                               \
    X(kernel, int, sceKernelQueryMemoryProtection, (void *, void **, void **, int *))                         \
    X(kernel, int, sceKernelAllocateDirectMemory, (int64_t, int64_t, size_t, size_t, int, int64_t *))         \
    X(kernel, int, sceKernelMapDirectMemory, (void **, size_t, int, int, int64_t, size_t))                    \
    X(kernel, int, sceKernelReleaseDirectMemory, (int64_t, size_t))                                           \
    X(kernel, int, sceKernelDlsym, (int, const char *, void **))                                              \
    X(kernel, int, sceKernelLoadStartModule, (const char *, size_t, const void *, uint32_t, void *, int *))   \
    X(kernel, int, sceKernelOpen, (const char *, int, uint16_t))                                              \
    X(kernel, int64_t, sceKernelWrite, (int, const void *, size_t))                                           \
    X(kernel, int, sceKernelClose, (int))                                                                     \
    X(kernel, int, sceKernelGetAppInfo, (int, void *))                                                        \
    X(SceSystemService, int, sceSystemServiceGetStatus, (uint8_t *))                                          \
    X(SceSystemService, int, sceSystemServiceReceiveEvent, (uint32_t *))                                      \
    X(kernel, int, sceKernelGetdents, (int, char *, int))                                                     \
    X(kernel, int, sceKernelAddUserEventEdge, (void *, int))                                                  \
    X(kernel, int, sceKernelTriggerUserEvent, (void *, int, void *))                                          \
    X(kernel, int, sceKernelDeleteUserEvent, (void *, int))                                                   \
    X(kernel, int, sceKernelWaitEqueue, (void *, void *, int, int *, unsigned *))                             \
    X(kernel, int, pthread_mutex_lock, (pthread_mutex_t *))                                                   \
    X(kernel, int, pthread_mutex_unlock, (pthread_mutex_t *))                                                 \
    X(kernel, int, pthread_create, (pthread_t *, const pthread_attr_t *, void *(*)(void *), void *))          \
    X(kernel, int, pthread_detach, (pthread_t))                                                               \
    X(kernel, int, socket, (int, int, int))                                                                   \
    X(kernel, int, connect, (int, const struct sockaddr *, socklen_t))                                        \
    X(kernel, int, setsockopt, (int, int, int, const void *, socklen_t))                                      \
    X(kernel, int, getsockopt, (int, int, int, void *, socklen_t *))                                       \
    X(kernel, int, fcntl, (int, int, long))                                                                \
    X(kernel, ssize_t, send, (int, const void *, size_t, int))                                                \
    X(kernel, ssize_t, recv, (int, void *, size_t, int))                                                      \
    X(kernel, int, poll, (struct pollfd *, nfds_t, int))                                                      \
    X(kernel, int, close, (int))                                                                              \
    X(kernel, int, sigaction, (int, const void *, void *))                                                    \
    X(kernel, int *, __error, (void))                                                                         \
    X(kernel, int, sceKernelAprResolveFilepathsToIdsAndFileSizes, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(kernel, int, sceKernelAprSubmitCommandBufferAndGetResult, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(kernel, int, sceKernelAprWaitCommandBuffer, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(SceSysmodule, int, sceSysmoduleIsLoaded, (uint32_t))                                                    \
    X(SceSysmodule, int, sceSysmoduleUnloadModule, (uint32_t))                                                \
    X(SceSysmodule, int, sceSysmoduleLoadModule, (uint32_t))                                                  \
    X(ScePad, int, scePadOpen, (int, int, int, const void *))                                                 \
    X(ScePad, int, scePadGetHandle, (int, int, int))                                                          \
    X(ScePad, int, scePadReadState, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadRead, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadReadStateExt, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadReadExt, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadGetControllerInformation, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadGetExtControllerInformation, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadDeviceClassGetExtendedInformation, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadIsValidHandle, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadSetVibration, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadSetVibrationMode, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadSetTriggerEffect, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadGetTriggerEffectState, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadSetLightBar, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadResetLightBar, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadSetMotionSensorState, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadSetTiltCorrectionState, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadSetAngularVelocityDeadbandState, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadResetOrientation, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadVrControllerRead, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadVrControllerReadCombinedState, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(ScePad, int, scePadVrControllerGetTriggerEffectState, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(SceAudioOut, int, sceAudioOutOpen, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(SceAudioOut, int, sceAudioOut2PortCreate, (uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)) \
    X(SceAudioOut, int, sceAudioOut2PortSetAttributes, (uint64_t, const void *, uint64_t)) \
    X(ScePad, int, scePadClose, (int))                                                                        \
    X(SceVideoOut, int, sceVideoOutOpen, (int, int, int, const void *))                                       \
    X(SceVideoOut, int, sceVideoOutClose, (int))                                                              \
    X(SceVideoOut, void, sceVideoOutSetBufferAttribute2, (void *, uint64_t, uint32_t, uint32_t, uint32_t, uint64_t, uint32_t, uint64_t)) \
    X(SceVideoOut, int, sceVideoOutRegisterBuffers2, (int, int, int, void *, int, void *, int, void *))       \
    X(SceVideoOut, int, sceVideoOutUnregisterBuffers, (int, int))                                             \
    X(SceVideoOut, int, sceVideoOutSubmitFlip, (int, int, int, int64_t))                                      \
    X(SceVideoOut, int, sceVideoOutConfigureOutput, (int, uint64_t, const void *, const void *, uint64_t))    \
    X(SceVideoOut, int, sceVideoOutGetFlipStatus, (int, void *))                                              \
    X(SceVideoOut, int, sceVideoOutIsFlipPending, (int))                                                      \
    X(SceVideoOut, int, sceVideoOutSetFlipRate, (int, int))                                                   \
    X(SceVideoOut, int, sceVideoOutWaitVblank, (int))                                                         \
    X(SceVideoOut, int, sceVideoOutGetVblankStatus, (int, void *))                                            \
    X(SceVideoOut, int, sceVideoOutGetOutputStatus, (int, void *))                                            \
    X(SceVideoOut, int, sceVideoOutGetResolutionStatus, (int, void *))                                        \
    X(SceVideoOut, int, sceVideoOutAddFlipEvent, (void *, int, void *))                                       \
    X(SceVideoOut, int, sceVideoOutAddVblankEvent, (void *, int, void *))                                     \
    X(SceVideoOut, int, sceVideoOutDeleteFlipEvent, (void *, int))                                            \
    X(SceVideoOut, int, sceVideoOutDeleteVblankEvent, (void *, int))                                          \
    X(SceAgc, uint32_t *, sceAgcDcbSetFlip, (void *, uint32_t, int32_t, uint32_t, int64_t))                   \
    X(SceAgc, uint32_t *, sceAgcDcbWaitUntilSafeForRendering, (void *, uint32_t, int32_t))                    \
    X(SceAgc, uint32_t *, sceAgcCbReleaseMem, (void *, uint8_t, int16_t, uint64_t, int8_t, void *, uint32_t, uint64_t, uint16_t, uint16_t, int8_t, int32_t)) \
    X(SceAgcDriver, int, sceAgcDriverSubmitDcb, (void *))                                                     \
    X(SceAgcDriver, uint32_t, sceAgcDriverWaitUntilSafeForRendering, (uint32_t **, uint32_t, uint32_t, uint32_t, int32_t)) \
    X(kernel, int, getpid, (void)) \
    X(kernel, int, sceKernelMunmap, (void *, size_t)) \
    X(kernel, int, sceKernelMprotect, (const void *, size_t, int)) \
    X(kernel, int, sceKernelMtypeprotect, (const void *, size_t, int, int)) \
    X(kernel, int, sceKernelVirtualQuery, (const void *, int, void *, size_t)) \
    X(kernel, int, sceKernelAvailableDirectMemorySize, (int64_t, int64_t, size_t, int64_t *, size_t *)) \
    X(kernel, const char *, sceKernelGetFsSandboxRandomWord, (void)) \
    REAIS_CHIP(X)

#define X(lib, ret, nome, args) extern ret (*r_##nome) args;
REAIS(X)
#undef X

extern mod_cabecalho fan_cabecalho;
extern mod_conversa g_conversa;

/* espelho.c: os olhos do jogo na TV, e o aviso do quadro ao PC */
void esp_reservar(void);                                        /* na entrada do jogo */
int  esp_apertado(uint64_t mib);                                /* 1 = o sistema tem menos que isto livre para nos */
void esp_oferecer(int da_tela, void *p, size_t n);              /* memoria que o jogo reservou para o PS VR2 (oferta.h) */
void esp_devolver_memoria(int da_tela);                        /* o jogo vai solta-la: so volta depois de largar tudo */
void esp_aguardar_oferta(void);                                /* o jogo vai entregar o espelho: esperar por ele */
void esp_registrar(int inicio, void *const *imagens, int n);    /* as imagens que o jogo da ao headset */
void esp_quadro(int imagem, int64_t arg);                       /* o jogo entregou um quadro */
void ritmo_quadro(int64_t arg);                                  /* o relogio do headset: um quadro novo */
void esp_abriu_tv(int handle);
void esp_fechou_tv(int handle);
int  esp_guardar_tv(int handle);                               /* em VR a porta fica conosco; 1 = nao fechar */
int  esp_devolver_tv(void);                                    /* a porta guardada, de volta ao jogo; -1 = nenhuma */
void esp_registrou_tv(int conjunto, int inicio, int n);
int  esp_tv(void);                                              /* a porta da TV, -1 = nenhuma */
int  esp_troca_tv(int indice);                                  /* a imagem que vai a TV no lugar da do jogo */
uint32_t *esp_flip_gpu(void *lista, int imagem, int64_t arg);   /* o jogo entrega o quadro pela GPU */
int esp_estado_trocas(uint64_t *feitas, int64_t *arg, int *imagem, int *pendentes);
void esp_troca_vista(uint64_t feitas);                          /* quem atende os avisos leu este estado */
void esp_espera_gpu(void);                                      /* a GPU passou pelo fim da lista do quadro anterior */
uint32_t esp_trocas_ate_agora(void);                            /* quantas trocas do headset o jogo ja entregou */
void esp_batida(void);                                          /* uma batida do relogio do headset */
uint64_t esp_imagem_lida(int imagem, uint32_t *pedido);        /* onde a GPU do jogo espera a imagem ser lida */
int  esp_assumiu_tv(void);                                      /* prova LOUSA2: a TV e so nossa durante o VR */
uint32_t *esp_flip_tv_nada(void *lista);                       /* no lugar da troca da TV do jogo */
void esp_ligar(void);                                           /* sobe a rede e a linha de trabalho, uma vez */
