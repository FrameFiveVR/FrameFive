/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: start-up, folders, files and battery on SteamOS. Based on NexoVR by LPZ. */
#include <android_native_app_glue.h>
#include <android/log.h>
#include <sys/system_properties.h>
#include "comum.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <spawn.h>
#include <sys/wait.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static char s_pasta[360], s_prog[360], s_lingua[3] = "en";
static struct android_app s_app;
const char *frame_pasta(void) { return s_pasta; }
const char *frame_programa(void) { return s_prog; }
const char *frame_lingua(void) { return s_lingua; }

int __android_log_write(int prio, const char *tag, const char *t)
{
    (void)tag;
    struct timespec c;
    clock_gettime(CLOCK_REALTIME, &c);
    struct tm d;
    localtime_r(&c.tv_sec, &d);
    fprintf(stderr, "%02d:%02d:%02d.%03d %c %s\n", d.tm_hour, d.tm_min, d.tm_sec, (int)(c.tv_nsec / 1000000), prio >= ANDROID_LOG_WARN ? 'W' : 'I', t);
    return 0;
}
int __system_property_get(const char *n, char *v)
{
    snprintf(v, PROP_VALUE_MAX, "%s", !strcmp(n, "ro.product.model") ? "Steam Frame" : "");
    if (!strcmp(n, "debug.nexovr.semsom") && getenv("FRAMEBRUG_NO_SOUND")) strcpy(v, "1");
    return (int)strlen(v);
}
void AConfiguration_getLanguage(AConfiguration *c, char *o) { (void)c; o[0] = s_lingua[0]; o[1] = s_lingua[1]; }
void ANativeActivity_finish(ANativeActivity *a) { (void)a; s_app.destroyRequested = 1; }
int ALooper_pollOnce(int ms, int *fd, int *ev, void **d)
{
    (void)fd; (void)ev; (void)d;
    if (ms > 0) usleep((useconds_t)ms * 1000);
    return -1;
}

struct AAsset { size_t n; uint8_t b[]; };
AAsset *AAssetManager_open(AAssetManager *m, const char *nome, int modo)
{
    (void)m; (void)modo;
    char c[480];
    snprintf(c, sizeof c, "%s/%s", s_prog, nome);
    FILE *f = fopen(c, "rb");
    struct stat st;
    if (!f || fstat(fileno(f), &st) != 0) { LOGW("file missing: %s", c); if (f) fclose(f); return NULL; }
    AAsset *a = malloc(sizeof *a + (size_t)st.st_size);
    if (a) a->n = fread(a->b, 1, (size_t)st.st_size, f);
    fclose(f);
    return a;
}
const void *AAsset_getBuffer(AAsset *a) { return a->b; }
long long AAsset_getLength64(AAsset *a) { return (long long)a->n; }
void AAsset_close(AAsset *a) { free(a); }

static int ler(const char *pasta, const char *nome, char *o, size_t n)
{
    char c[400];
    snprintf(c, sizeof c, "/sys/class/power_supply/%s/%s", pasta, nome);
    FILE *f = fopen(c, "r");
    if (!f) return 0;
    const int ok = fgets(o, (int)n, f) != NULL;
    fclose(f);
    return ok;
}
int frame_bateria(void)
{
    DIR *d = opendir("/sys/class/power_supply");
    int r = -1;
    for (struct dirent *e; d && r < 0 && (e = readdir(d));) {
        char t[64], alcance[32];
        if (e->d_name[0] == '.' || !ler(e->d_name, "type", t, sizeof t) || strncmp(t, "Battery", 7)) continue;
        if (ler(e->d_name, "scope", alcance, sizeof alcance) && !strncmp(alcance, "Device", 6)) continue;   /* a controller's */
        if (!ler(e->d_name, "capacity", t, sizeof t)) continue;
        r = atoi(t);
        if (ler(e->d_name, "status", t, sizeof t) && (!strncmp(t, "Charging", 8) || !strncmp(t, "Full", 4))) r += 1000;
    }
    if (d) closedir(d);
    return r;
}

static int um_log_ps5(const struct dirent *e) { return !strncmp(e->d_name, "ps5-2", 5) && strstr(e->d_name, ".log"); }
static int um_log(const struct dirent *e) { return !strncmp(e->d_name, MARCA_MIN "-2", sizeof MARCA_MIN + 1) && strstr(e->d_name, ".log"); }
/* started without start.sh (FrameDrop, Steam's devkit upload): find SteamVR and keep a log by ourselves */
static void preparar(void)
{
    static const char vr[] = "/opt/steamvr/steamxr_linuxarm64.json";
    if (!getenv("XR_RUNTIME_JSON") && access(vr, R_OK) == 0) setenv("XR_RUNTIME_JSON", vr, 1);
    if (isatty(2) || getenv("FRAMEBRUG_STDERR")) return;
    /* a folder that is easy to find; the last ten starts stay, each with its time in the name */
    const char *h = getenv("HOME");
    char p[320], l[400], t[32];
    snprintf(p, sizeof p, "%.280s/" MARCA "-logs", h ? h : "/tmp");
    mkdir(p, 0755);
    const time_t agora = time(NULL);
    struct tm d;
    localtime_r(&agora, &d);
    strftime(t, sizeof t, "%Y%m%d-%H%M%S", &d);
    snprintf(l, sizeof l, "%s/" MARCA_MIN "-%s.log", p, t);
    struct dirent **e = NULL;
    const int n = scandir(p, &e, um_log, alphasort);
    for (int i = 0; i < n; i++) {
        char velho[620];
        snprintf(velho, sizeof velho, "%s/%s", p, e[i]->d_name);
        if (i < n - 9) unlink(velho);
        free(e[i]);
    }
    free(e);
    const int np = scandir(p, &e, um_log_ps5, alphasort);
    for (int i = 0; i < np; i++) {
        char velho[620];
        snprintf(velho, sizeof velho, "%s/%s", p, e[i]->d_name);
        if (i < np - 9) unlink(velho);
        free(e[i]);
    }
    if (np >= 0) free(e);
    if (freopen(l, "w", stderr)) { setvbuf(stderr, NULL, _IOLBF, 0); dup2(2, 1); }
}

/* The display's rate. SteamVR runs each app at the rate in its per-app setting and offers no other through OpenXR, so
 * the program writes that setting itself with SteamVR's own tool (found out by Moonlight XR for the Frame, GPL-3.0).
 * Only our own app's setting is touched. Which app we are comes from Steam. */
extern char **environ;
static unsigned meu_app(void)
{
    const char *v = getenv("SteamAppId");
    unsigned long long n = v ? strtoull(v, NULL, 10) : 0;
    if (n && n <= 0xffffffffull) return (unsigned)n;
    v = getenv("SteamGameId");                   /* a shortcut's: the app in the upper half */
    n = v ? strtoull(v, NULL, 10) : 0;
    if (n >> 32) return (unsigned)(n >> 32);
    if (n) return (unsigned)n;
    static const char *const caminhos[] = {"STEAM_COMPAT_SHADER_PATH", "STEAM_FOSSILIZE_DUMP_PATH", "MESA_SHADER_CACHE_DIR", "MESA_GLSL_CACHE_DIR"};
    for (size_t i = 0; i < sizeof caminhos / sizeof *caminhos; i++) {
        const char *c = getenv(caminhos[i]), *p = c ? strstr(c, "/shadercache/") : NULL;
        n = p ? strtoull(p + 13, NULL, 10) : 0;
        if (n && n <= 0xffffffffull) return (unsigned)n;
    }
    return 0;
}
/* Our own pictures in the Steam library: a sideloaded title is a black tile. Steam reads custom pictures from
 * userdata/<person>/config/grid/<app>..., where the person can also put them by hand. Only names with our own app number are
 * written, and nothing that is already there is replaced. Steam shows them after it starts again. */
static int tem_atalho(const char *vdf, unsigned app)
{
    FILE *f = fopen(vdf, "rb");
    if (!f) return 0;
    unsigned char *b = malloc(1 << 20), alvo[10] = {'a', 'p', 'p', 'i', 'd', 0, (unsigned char)app, (unsigned char)(app >> 8), (unsigned char)(app >> 16), (unsigned char)(app >> 24)};
    const size_t n = b ? fread(b, 1, 1 << 20, f) : 0;
    const int tem = b && n && memmem(b, n, alvo, sizeof alvo) != NULL;
    free(b);
    fclose(f);
    return tem;
}
static int copiar(const char *de, const char *para)
{
    char temp[900], b[16384];
    snprintf(temp, sizeof temp, "%s.ff-new", para);
    FILE *a = fopen(de, "rb"), *c = a ? fopen(temp, "wb") : NULL;
    int ok = c != NULL;
    for (size_t n; ok && (n = fread(b, 1, sizeof b, a)) > 0;) ok = fwrite(b, 1, n, c) == n;
    if (a) { ok = ok && !ferror(a); fclose(a); }
    if (c) ok = fclose(c) == 0 && ok;
    if (c && (!ok || rename(temp, para) != 0)) { unlink(temp); ok = 0; }
    return ok;
}
static void capas_da_steam(void)
{
    static const char *const raizes[] = {".local/share/Steam", ".steam/steam", ".steam/root"};
    static const char *const nossas[4][2] = {{"cover", "p"}, {"banner", ""}, {"hero", "_hero"}, {"logo", "_logo"}};
    const char *h = getenv("HOME");
    const unsigned app = meu_app();
    char u[500], prog[420], um[16] = "";
    DIR *d = NULL;
    if (!app || !h || !s_prog[0]) return;
    snprintf(prog, sizeof prog, "%s", s_prog);   /* the folder the program is in */
    for (size_t i = 0; i < 3 && !d; i++) {
        snprintf(u, sizeof u, "%s/%s/userdata", h, raizes[i]);
        d = opendir(u);
    }
    if (!d) { LOGI("steam pictures: no userdata folder"); return; }
    int pessoas = 0, certo = 0;
    for (struct dirent *e; (e = readdir(d));) {   /* the person whose list has us; if none says so, the only one there is */
        char vdf[600];
        if (e->d_name[0] < '1' || e->d_name[0] > '9' || strlen(e->d_name) >= sizeof um) continue;
        snprintf(vdf, sizeof vdf, "%s/%s/config/shortcuts.vdf", u, e->d_name);
        const int tem = tem_atalho(vdf, app);
        if (tem || !certo) snprintf(um, sizeof um, "%s", e->d_name);
        certo |= tem;
        pessoas++;
        if (tem) break;
    }
    closedir(d);
    if (!pessoas || (!certo && pessoas != 1)) { LOGI("steam pictures: %d people, none has us", pessoas); return; }
    char grade[600];
    snprintf(grade, sizeof grade, "%s/%s/config", u, um);
    if (access(grade, F_OK) != 0) return;
    snprintf(grade, sizeof grade, "%s/%s/config/grid", u, um);
    mkdir(grade, 0755);
    int postas = 0, havia = 0;
    for (int i = 0; i < 4; i++) {
        char de[500], para[700], jpg[700];
        snprintf(de, sizeof de, "%s/steam/%s.png", prog, nossas[i][0]);
        snprintf(para, sizeof para, "%s/%u%s.png", grade, app, nossas[i][1]);
        snprintf(jpg, sizeof jpg, "%s/%u%s.jpg", grade, app, nossas[i][1]);
        if (access(para, F_OK) == 0 || access(jpg, F_OK) == 0) havia++;
        else postas += copiar(de, para);
    }
    LOGI("steam pictures: app %u, %d placed, %d already there%s", app, postas, havia, postas ? "; Steam shows them after a restart" : "");
}
static int mandar_hz(int hz, const char *por)
{
    const char *prog = getenv("FRAMEBRUG_VRCMD");
    if (!prog) prog = "/opt/steamvr/bin/linuxarm64/vrcmd";
    const unsigned app = meu_app();
    if (!app || access(prog, X_OK) != 0) {
        LOGW("display rate: %d Hz not set (%s): %s", hz, por, app ? "SteamVR's vrcmd is not there" : "Steam did not say which app we are");
        return -1;
    }
    char chave[64], valor[16];
    snprintf(chave, sizeof chave, "steam.app.%u.preferredRefreshRate", app);
    snprintf(valor, sizeof valor, "%d", hz);
    char *const args[] = {(char *)prog, "--set-settings-int", chave, valor, NULL};
    size_t n = 0, k = 0;
    while (environ[n]) n++;
    char **amb = calloc(n + 1, sizeof *amb);     /* vrcmd brings its own libraries */
    if (!amb) return -1;
    for (size_t i = 0; i < n; i++) if (strncmp(environ[i], "LD_LIBRARY_PATH=", 16)) amb[k++] = environ[i];
    pid_t p = 0;
    const int e = posix_spawn(&p, prog, NULL, NULL, args, amb);
    free(amb);
    if (e) { LOGW("display rate: vrcmd did not start (%s)", strerror(e)); return -1; }
    int st = 0, fim = 0;
    for (int i = 0; i < 100 && !(fim = waitpid(p, &st, WNOHANG)); i++) usleep(30000);
    if (!fim) { kill(p, SIGKILL); waitpid(p, &st, 0); }
    const int ok = fim == p && WIFEXITED(st) && WEXITSTATUS(st) == 0;
    LOGI("display rate: %s = %d Hz (%s): %s", chave, hz, por, ok ? "set" : !fim ? "vrcmd took over 3 s" : "vrcmd failed");
    return ok ? 0 : -1;
}
static pthread_mutex_t s_hz_trava = PTHREAD_MUTEX_INITIALIZER;
static int s_hz_quer, s_hz_tem, s_hz_linha;
static char s_hz_por[64];
static void *linha_hz(void *x)
{
    (void)x;
    for (;;) {
        char por[64];
        pthread_mutex_lock(&s_hz_trava);
        const int hz = s_hz_quer;
        if (hz == s_hz_tem) s_hz_linha = 0;
        else { s_hz_tem = hz; snprintf(por, sizeof por, "%s", s_hz_por); }
        const int segue = s_hz_linha;
        pthread_mutex_unlock(&s_hz_trava);
        if (!segue) return NULL;
        mandar_hz(hz, por);                      /* failed: not again until another rate is wanted */
    }
}
void frame_hz(int hz, int esperar, const char *por)
{
    if (hz <= 0) return;
    pthread_t t;
    int nova = 0;
    pthread_mutex_lock(&s_hz_trava);
    if (hz != s_hz_quer) {
        s_hz_quer = hz;
        snprintf(s_hz_por, sizeof s_hz_por, "%s", por);
        nova = !s_hz_linha;
        if (nova) s_hz_linha = pthread_create(&t, NULL, linha_hz, NULL) == 0;
        nova = nova && s_hz_linha;
    }
    pthread_mutex_unlock(&s_hz_trava);
    if (!nova) return;
    if (esperar) pthread_join(t, NULL);
    else pthread_detach(t);
}

void frame_sair(void) { s_app.destroyRequested = 1; }
static void sair(int s) { (void)s; s_app.destroyRequested = 1; }
static void criar_pasta(char *c)
{
    for (char *p = c + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(c, 0755); *p = '/'; }
    mkdir(c, 0755);
}
/* the first start under another name: the settings and the known PS5 of the test versions (Framebrug) come along (copied, not moved) */
static void trazer_ajustes(void)
{
    static const char *const nomes[] = {"nexovr.txt", "ps5_visto.txt"};
    char de[420], para[420], b[4096];
    const char *fim = strrchr(s_pasta, '/');
    if (!fim) return;
    snprintf(para, sizeof para, "%s/%s", s_pasta, nomes[0]);
    if (access(para, F_OK) == 0) return;
    for (int i = 0; i < 2; i++) {
        snprintf(de, sizeof de, "%.*s/framebrug/%s", (int)(fim - s_pasta), s_pasta, nomes[i]);
        snprintf(para, sizeof para, "%s/%s", s_pasta, nomes[i]);
        FILE *a = fopen(de, "r"), *c = a ? fopen(para, "w") : NULL;
        for (size_t n; c && (n = fread(b, 1, sizeof b, a)) > 0;) fwrite(b, 1, n, c);
        if (c) fclose(c);
        if (a) fclose(a);
    }
}
int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--version")) { puts(MARCA " " FRAMEBRUG_VERSAO " (based on NexoVR " APP_VERSAO " by LPZ)"); return 0; }
    const char *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME"), *l = getenv("LC_ALL");
    if (x && *x) snprintf(s_pasta, sizeof s_pasta, "%s/" MARCA_MIN, x);
    else snprintf(s_pasta, sizeof s_pasta, "%s/.local/share/" MARCA_MIN, h ? h : "/tmp");
    criar_pasta(s_pasta);
    trazer_ajustes();
    preparar();
    const ssize_t n = readlink("/proc/self/exe", s_prog, sizeof s_prog - 1);
    s_prog[n > 0 ? n : 0] = 0;
    char *b = strrchr(s_prog, '/');
    if (b) *b = 0;
    if (!l || !*l) l = getenv("LANG");
    if (l && strlen(l) >= 2 && l[0] >= 'a' && l[1] >= 'a') memcpy(s_lingua, l, 2);
    signal(SIGINT, sair);
    signal(SIGTERM, sair);
    signal(SIGPIPE, SIG_IGN);
    LOGI(MARCA " " FRAMEBRUG_VERSAO ", settings in %s", s_pasta);
    capas_da_steam();
    static ANativeActivity at;
    at.externalDataPath = s_pasta;
    s_app.activity = &at;
    android_main(&s_app);
    return 0;
}
