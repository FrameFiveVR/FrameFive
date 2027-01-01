/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * Achar o PS5 na rede, ligar o NexoVR nele e trazer versoes novas, tudo sem PC.
 * O programa do PS5 vem dentro do app (assets/framefive-ps5.elf): os dois sao sempre da mesma versao. */
#include "nexo.h"
#include "atualizar.h"
#include "aparelho.h"

#include <android/asset_manager.h>
#include <android/native_activity.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

atualizar_t g_atu = {.baixa = -1};
static ANativeActivity *s_at;
static char s_pasta[400];
static _Atomic uint32_t s_digitado;

static void linha(void *(*f)(void *))
{
    pthread_t t;
    if (pthread_create(&t, NULL, f, NULL) == 0) pthread_detach(t);
}

/* -- achar o PS5 --------------------------------------------------------------------- */
static int chamar(uint32_t ip)   /* liga sem esperar */
{
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(PORTA_CARREGADOR), .sin_addr.s_addr = ip};
    if (connect(fd, (struct sockaddr *)&a, sizeof a) != 0 && errno != EINPROGRESS) { close(fd); return -1; }
    return fd;
}
static int ligou(int fd)
{
    int e = 1;
    socklen_t k = sizeof e;
    return getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &k) == 0 && e == 0;
}
/* o primeiro destes que atende (0 = nenhum) */
static uint32_t quem_atende(const uint32_t *ip, int n, int prazo_ms)
{
    struct pollfd p[64];
    uint32_t achou = 0;
    for (int de = 0; de < n && !achou; de += 64) {
        const int q = n - de < 64 ? n - de : 64;
        int vivos = 0;
        for (int i = 0; i < q; i++) {
            p[i] = (struct pollfd){.fd = chamar(ip[de + i]), .events = POLLOUT};
            vivos += p[i].fd >= 0;
        }
        const double fim = agora_ms() + prazo_ms;
        while (vivos > 0 && !achou) {
            const double falta = fim - agora_ms();
            if (falta <= 0 || poll(p, (nfds_t)q, (int)falta + 1) <= 0) break;
            for (int i = 0; i < q; i++) {
                if (p[i].fd < 0 || !p[i].revents) continue;
                if (!achou && ligou(p[i].fd)) achou = ip[de + i];
                close(p[i].fd);
                p[i].fd = -1;
                vivos--;
            }
        }
        for (int i = 0; i < q; i++) if (p[i].fd >= 0) close(p[i].fd);
    }
    return achou;
}
static uint32_t lembrado(void)
{
    char c[480], t[32] = {0};
    uint32_t ip = 0;
    snprintf(c, sizeof c, "%s/ps5_visto.txt", s_pasta);
    FILE *f = fopen(c, "r");
    if (!f) return 0;
    if (fgets(t, sizeof t, f)) { t[strcspn(t, " \r\n")] = 0; if (inet_pton(AF_INET, t, &ip) != 1) ip = 0; }
    fclose(f);
    return ip;
}
static void lembrar(uint32_t ip)
{
    char c[480], t[INET_ADDRSTRLEN];
    if (!ip || ip == htonl(INADDR_LOOPBACK) || ip == lembrado()) return;
    snprintf(c, sizeof c, "%s/ps5_visto.txt", s_pasta);
    FILE *f = fopen(c, "w");
    if (!f) return;
    fputs(inet_ntop(AF_INET, &ip, t, sizeof t), f);
    fclose(f);
}
static uint32_t varrer(void)   /* os vizinhos da mesma rede: ate 254 enderecos */
{
    struct ifaddrs *l = NULL;
    uint32_t achou = 0;
    if (getifaddrs(&l) != 0) return 0;
    for (struct ifaddrs *a = l; a && !achou; a = a->ifa_next) {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET) continue;
        const uint32_t eu = ntohl(((struct sockaddr_in *)a->ifa_addr)->sin_addr.s_addr);
        if (!atu_de_casa(eu)) continue;
        uint32_t v[254];
        int n = 0;
        for (uint32_t i = 1; i < 255; i++) if (((eu & ~255u) | i) != eu) v[n++] = htonl((eu & ~255u) | i);
        achou = quem_atende(v, n, 700);
    }
    freeifaddrs(l);
    return achou;
}
/* So procura com o menu na conexao e sem o PS5 ligado. Achou, para: cada pergunta ocupa o carregador do console um instante. */
static void *procurar(void *x)
{
    (void)x;
    double proxima = 0;
    for (;; usleep(250000)) {
        const uint32_t dig = atomic_exchange(&s_digitado, 0);
        if (dig) {
            const uint32_t foi = quem_atende(&dig, 1, 3000);
            if (foi) { atomic_store(&g_atu.ps5, foi); lembrar(foi); }
            atomic_store(&g_atu.ip_digitado, foi ? 2 : 3);
            LOGI("PS5 pelo endereco digitado: %s", foi ? "respondeu" : "nao respondeu");
            continue;
        }
        if (biblio_ligada()) {   /* ja esta ligado: o achado deixa de valer (o console pode reiniciar depois) */
            lembrar(rede_ip_ps5());
            if (!atomic_load(&g_atu.envio)) atomic_store(&g_atu.ps5, 0);
            proxima = 0;
            continue;
        }
        if (!atomic_load(&g_atu.procura) || atomic_load(&g_atu.ps5) || atomic_load(&g_atu.envio) == 1 || agora_ms() < proxima) continue;
        const uint32_t antes = lembrado();
        uint32_t ip = antes ? quem_atende(&antes, 1, 1000) : 0;
        if (!ip) ip = varrer();
        if (ip) { lembrar(ip); LOGI("PS5 achado, com o carregador pronto"); }
        atomic_store(&g_atu.ps5, ip);
        proxima = agora_ms() + 8000;
    }
    return NULL;
}
int atu_ip(const char *t)
{
    uint32_t ip = 0;
    if (inet_pton(AF_INET, t, &ip) != 1 || !atu_de_casa(ntohl(ip))) return -1;
    atomic_store(&g_atu.ip_digitado, 1);
    atomic_store(&s_digitado, ip);
    return 0;
}

/* -- ligar o NexoVR no PS5 ----------------------------------------------------------- */
static int mandar_tudo(uint32_t ip, const uint8_t *b, size_t n)
{
    const int fd = chamar(ip);
    if (fd < 0) return -1;
    struct pollfd p = {.fd = fd, .events = POLLOUT};
    int rc = poll(&p, 1, 3000) == 1 && ligou(fd) ? 0 : -1;
    for (size_t foi = 0; rc == 0 && foi < n;) {
        p.revents = 0;
        if (poll(&p, 1, 5000) != 1) { rc = -2; break; }
        const ssize_t k = send(fd, b + foi, n - foi, MSG_NOSIGNAL);
        if (k > 0) foi += (size_t)k;
        else if (errno != EAGAIN && errno != EINTR) rc = -2;
    }
    if (rc == 0) {   /* o fim do arquivo e o fim da ligacao */
        shutdown(fd, SHUT_WR);
        p.events = POLLIN;
        poll(&p, 1, 3000);
    }
    close(fd);
    return rc;
}
static void *enviar(void *x)
{
    (void)x;
    const uint32_t ip = atomic_load(&g_atu.ps5) ? atomic_load(&g_atu.ps5) : biblio_ligada() && !rede_no_cabo() ? rede_ip_ps5() : lembrado();
    AAsset *a = AAssetManager_open(s_at->assetManager, "framefive-ps5.elf", AASSET_MODE_BUFFER);
    const uint8_t *b = a ? AAsset_getBuffer(a) : NULL;
    const size_t n = a ? (size_t)AAsset_getLength64(a) : 0;
    const int rc = !ip ? -3 : !b || n < 4 || memcmp(b, "\177ELF", 4) ? -4 : mandar_tudo(ip, b, n);
    if (a) AAsset_close(a);
    LOGI("ligar no PS5: programa " APP_VERSAO ", %u bytes: %s (%d)", (unsigned)n, rc ? "nao deu" : "enviado", rc);
    if (rc) atomic_store(&g_atu.ps5, 0);   /* procura de novo */
    atomic_store(&g_atu.envio, rc ? 3 : 2);
    return NULL;
}
void atu_enviar(void)
{
    int e = atomic_load(&g_atu.envio);
    if (e == 1 || !atomic_compare_exchange_strong(&g_atu.envio, &e, 1)) return;
    linha(enviar);
}

#ifdef NEXO_FRAME
/* no in-app updates and no sending of reports from this version: those services belong to NexoVR */
int atu_continuar(void) { return 0; }
void atu_baixar(void) {}
void atu_java_relato(const char *url, const char *arquivo, char *codigo, size_t n) { (void)url; (void)arquivo; if (n) codigo[0] = 0; }
void atu_iniciar(void *atividade)
{
    s_at = atividade;
    snprintf(s_pasta, sizeof s_pasta, "%s", s_at->externalDataPath);
    linha(procurar);
}
#else
/* -- a versao nova do app ------------------------------------------------------------- */
static jclass s_cl;
static jmethodID s_ultima, s_instalar, s_andamento;
static int limpar_erro(JNIEnv *e)
{
    if (!(*e)->ExceptionCheck(e)) return 0;
    (*e)->ExceptionClear(e);
    return 1;
}
static jclass achar_classe(JNIEnv *e, const char *nome)   /* as nossas so aparecem pelo carregador da atividade */
{
    jclass ca = (*e)->GetObjectClass(e, s_at->clazz), cl = (*e)->FindClass(e, "java/lang/ClassLoader");
    jobject meu = (*e)->CallObjectMethod(e, s_at->clazz, (*e)->GetMethodID(e, ca, "getClassLoader", "()Ljava/lang/ClassLoader;"));
    if (limpar_erro(e) || !meu) return NULL;
    jobject c = (*e)->CallObjectMethod(e, meu, (*e)->GetMethodID(e, cl, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;"),
                                       (*e)->NewStringUTF(e, nome));
    return limpar_erro(e) ? NULL : (jclass)c;
}
void atu_java_relato(const char *url, const char *arquivo, char *codigo, size_t n)
{
    JNIEnv *e;
    codigo[0] = 0;
    if ((*s_at->vm)->AttachCurrentThread(s_at->vm, &e, NULL) != JNI_OK) return;
    (*e)->PushLocalFrame(e, 32);
    jclass c = achar_classe(e, "com.nexovr.app.Relato");
    jmethodID m = c ? (*e)->GetStaticMethodID(e, c, "enviar", "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;") : NULL;
    if (!limpar_erro(e) && m) {
        jstring s = (*e)->CallStaticObjectMethod(e, c, m, (*e)->NewStringUTF(e, url), (*e)->NewStringUTF(e, arquivo));
        const char *t = limpar_erro(e) || !s ? NULL : (*e)->GetStringUTFChars(e, s, NULL);
        if (t) { snprintf(codigo, n, "%s", t); (*e)->ReleaseStringUTFChars(e, s, t); }
    }
    (*e)->PopLocalFrame(e, NULL);
    (*s_at->vm)->DetachCurrentThread(s_at->vm);
}
static int classe_java(JNIEnv *e)
{
    if (s_cl) return 1;
    jclass c = achar_classe(e, "com.nexovr.app.Atualizador");
    if (!c) return 0;
    s_ultima = (*e)->GetStaticMethodID(e, c, "ultima", "()Ljava/lang/String;");
    s_andamento = (*e)->GetStaticMethodID(e, c, "andamento", "()I");
    s_instalar = (*e)->GetStaticMethodID(e, c, "instalar", "(Landroid/app/Activity;Ljava/lang/String;Ljava/lang/String;)V");
    if (limpar_erro(e) || !s_ultima || !s_andamento || !s_instalar) return 0;
    s_cl = (*e)->NewGlobalRef(e, c);
    return 1;
}
static void marcar(const char *versao)   /* pediu para atualizar os dois: depois de reabrir, falta o PS5 */
{
    char c[480];
    snprintf(c, sizeof c, "%s/atualizando.txt", s_pasta);
    if (!versao) { unlink(c); return; }
    FILE *f = fopen(c, "w");
    if (f) { fputs(versao, f); fclose(f); }
}
static int s_continuar;
int atu_continuar(void) { const int c = s_continuar; s_continuar = 0; return c; }

static _Atomic int s_pediu;
static void *versoes(void *x)
{
    (void)x;
    JNIEnv *e;
    if ((*s_at->vm)->AttachCurrentThread(s_at->vm, &e, NULL) != JNI_OK) return NULL;
    (*e)->PushLocalFrame(e, 32);
    if (!classe_java(e)) { LOGW("atualizar: sem a parte de Java"); (*s_at->vm)->DetachCurrentThread(s_at->vm); return NULL; }
    double proxima = agora_ms() + 3000;
    for (;; usleep(250000)) {
        if (atomic_exchange(&s_pediu, 0) && atomic_load(&g_atu.conferiu)) {
            (*e)->PushLocalFrame(e, 8);
            marcar(g_atu.nova);
            (*e)->CallStaticVoidMethod(e, s_cl, s_instalar, s_at->clazz, (*e)->NewStringUTF(e, g_atu.nova),
                                       (*e)->NewStringUTF(e, g_modelo.tipo == AP_FRACO ? "NexoVR-Quest1.apk" : "NexoVR.apk"));
            int p = limpar_erro(e) ? 300 : 0;
            while (p < 300) {
                atomic_store(&g_atu.baixa, p);
                usleep(200000);
                p = (*e)->CallStaticIntMethod(e, s_cl, s_andamento);
            }
            marcar(NULL);
            atomic_store(&g_atu.baixa, p);
            LOGI("atualizar o app para %s: %s", g_atu.nova, p == 301 ? "a pessoa desistiu" : "nao deu");
            (*e)->PopLocalFrame(e, NULL);
        }
        if (atomic_load(&g_atu.conferiu) || agora_ms() < proxima) continue;   /* uma vez por abertura do app */
        proxima = agora_ms() + 60000;                                      /* sem internet: tenta de novo */
        (*e)->PushLocalFrame(e, 8);
        jstring s = (*e)->CallStaticObjectMethod(e, s_cl, s_ultima);
        const char *t = limpar_erro(e) || !s ? NULL : (*e)->GetStringUTFChars(e, s, NULL);
        if (t && atu_versao(t) >= 0) {
            snprintf(g_atu.nova, sizeof g_atu.nova, "%s", t);
            atomic_store(&g_atu.conferiu, 1);
            LOGI("atualizar: a ultima versao publicada e a %s; esta e a " APP_VERSAO, t);
        }
        if (t) (*e)->ReleaseStringUTFChars(e, s, t);
        (*e)->PopLocalFrame(e, NULL);
    }
    return NULL;
}
void atu_baixar(void)
{
    const int b = atomic_load(&g_atu.baixa);
    if (b >= 0 && b < 300) return;
    atomic_store(&g_atu.baixa, 0);
    atomic_store(&s_pediu, 1);
}

void atu_iniciar(void *atividade)
{
    s_at = atividade;
    snprintf(s_pasta, sizeof s_pasta, "%s", s_at->externalDataPath ? s_at->externalDataPath : "");
    char c[480], t[16] = {0};
    snprintf(c, sizeof c, "%s/atualizando.txt", s_pasta);
    FILE *f = fopen(c, "r");
    if (f) {
        if (fgets(t, sizeof t, f)) s_continuar = !strcmp(t, APP_VERSAO);
        fclose(f);
        marcar(NULL);
    }
    linha(procurar);
    linha(versoes);
}
#endif
