/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * O desenho, portado da pagina (quest/index.html): a imagem do PS5 posta no giro
 * de cabeca de onde foi desenhada (numero do quadro na faixa de cima), placa 1,5x
 * com a borda que apaga aos poucos, densidade maior no centro e um realce leve. */
#include "comum.h"
#include "nexo.h"

#ifdef NEXO_FRAME
#include "ritmo.h"
int video_esperando(void);
void video_vao(int qual, double ms);
double g_batida_ms = 1000.0 / 72, g_passo_ms = 1000.0 / 60;   /* the display, and the game (principal.c) */
#endif
int g_falhou, g_falha_cod;   /* imagens que o leitor nao entregou com fila > 0 (diagnostico das quedas) */

#define EGL_EGLEXT_PROTOTYPES
#define GL_GLEXT_PROTOTYPES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#ifdef NEXO_FRAME
#include <frame_gl.h>
#endif
#include <android/hardware_buffer.h>
#include <math.h>
#include <media/NdkImageReader.h>
#include <string.h>

int g_saida_srgb = 1;   /* a troca de imagens do OpenXR e sRGB: o shader entrega cor linear */

static PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC p_cliente;
static PFNEGLCREATEIMAGEKHRPROC p_criar_img;
static PFNEGLDESTROYIMAGEKHRPROC p_apagar_img;
static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC p_alvo_img;

/* -- programas ---------------------------------------------------------------------- */
static const char *CAB = "#version 300 es\nprecision highp float;precision highp int;\n";
static const char *CAB_EXT = "#version 300 es\n#extension GL_OES_EGL_image_external_essl3 : require\n"
                             "precision highp float;precision highp int;\n";

/* o numero do quadro: 12 casas na faixa de cima, de 1/36 da largura;
 * inicio 1 0, 8 bits, paridade, fim 1. y = a altura da faixa na imagem. */
static const char *CODIGO =
    "uniform mediump samplerExternalOES s;uniform vec2 recorte;uniform float cx;\n"
    "int casa(int k,float y){return texture(s,vec2((float(k)+.5)/cx,y)*recorte).g>.5?1:0;}\n"
    "int codigo(float y){int c=0,p=0;for(int k=2;k<10;k++){int b=casa(k,y);c=c*2+b;p^=b;}\n"
    "  return casa(0,y)==1&&casa(1,y)==0&&casa(11,y)==1&&casa(10,y)==p?c:-1;}\n";

static const char *VS_CHEIO = "void main(){vec2 a=vec2(gl_VertexID&1,gl_VertexID>>1);gl_Position=vec4(a*2.-1.,0.,1.);}\n";
static const char *FS_LE = "out vec4 o;void main(){int c=codigo(.025);o=c<0?vec4(0.,0.,0.,1.):vec4(float(c)/255.,1.,0.,1.);}\n";
static const char *VS_IMAGEM =
    "uniform mat4 p;uniform mat3 v;uniform vec4 giros[32],agora,tans;uniform int olho;uniform sampler2D cod;out vec2 c;\n"
    "vec3 gira(vec4 q,vec3 a){return a+2.*cross(q.xyz,cross(q.xyz,a)+q.w*a);}\n"
    /* a placa passa 25% da imagem de cada lado: se o giro passar da folga, a beira apaga aos poucos em vez de cortar */
    "void main(){vec2 a=vec2(gl_VertexID&1,gl_VertexID>>1)*1.5-.25;\n"
    "  vec4 k=textureLod(cod,vec2(.5),0.);int n=k.g>.5?int(k.r*255.+.5):-1;\n"
    "  vec4 q=n<0?agora:giros[n&31];if(dot(q,q)<.5)q=agora;\n"
    "  vec4 t=olho==0?tans:tans.yxzw;\n"
    "  c=vec2(mix(-t.x,t.y,a.x),mix(t.w,-t.z,a.y));\n"
    "  gl_Position=p*vec4(v*gira(normalize(q),vec3(mix(-t.x,t.y,a.x),mix(-t.w,t.z,a.y),-1.)),1.);}\n";

static const char *FS_IMAGEM =
    "uniform mediump samplerExternalOES s;uniform vec2 recorte;uniform int olho;uniform vec4 tans;\n"
    "uniform float centro,alto,y0,nit,srgb,luz,fino;uniform vec3 cor;uniform vec2 px;in vec2 c;out vec4 o;\n"
#ifdef NEXO_FRAME   /* sharpen on brightness alone and read the colour once: half the texture reads (gl.c) */
    "vec3 tx(vec2 q){return vec3(frame_y(s,q*recorte));}\n"
#else
    "vec3 tx(vec2 q){return texture(s,q*recorte).rgb;}\n"
#endif
    /* realce adaptativo fraco (a ideia do CAS da AMD, conta escrita aqui): age menos onde ja ha contraste */
    /* leitura cubica (Catmull-Rom em 5 leituras): a simples borra os riscos finos ao ampliar */
    "vec3 cubica(vec2 q){vec2 s=q/px,i=floor(s-.5)+.5,f=s-i;\n"
    "  vec2 a=f*(-.5+f*(1.-.5*f)),b=1.+f*f*(-2.5+1.5*f),d=f*(.5+f*(2.-1.5*f)),e=f*f*(-.5+.5*f),m=b+d;\n"
    "  vec2 p0=(i-1.)*px,p1=(i+d/m)*px,p3=(i+2.)*px;\n"
    "  vec4 r=vec4(tx(p1),1.)*m.x*m.y+vec4(tx(vec2(p1.x,p0.y)),1.)*m.x*a.y+vec4(tx(vec2(p0.x,p1.y)),1.)*a.x*m.y\n"
    "    +vec4(tx(vec2(p3.x,p1.y)),1.)*e.x*m.y+vec4(tx(vec2(p1.x,p3.y)),1.)*m.x*e.y;\n"
    "  return clamp(r.rgb/r.a,0.,1.);}\n"
    /* so no centro, onde o olho ve o detalhe: some entre ~27 e ~31 graus, para nao gastar a GPU nas bordas */
    "vec3 ler(vec2 q){float w=fino*(1.-smoothstep(.5,.6,max(abs(c.x),abs(c.y))));\n"
    "  if(w<=0.)return tx(q);vec3 r=cubica(q);return w<1.?mix(tx(q),r,w):r;}\n"
    /* o realce some entre ~38 e ~42 graus: na borda o video tem poucos pontos e a lente ja borra */
    "vec3 nitido(vec2 q){vec3 c0=ler(q);float k=1.-smoothstep(.78,.9,max(abs(c.x),abs(c.y)));if(nit*k<=0.)return c0;\n"
    "  vec3 a=tx(q-vec2(0.,px.y)),b=tx(q-vec2(px.x,0.)),d=tx(q+vec2(px.x,0.)),e=tx(q+vec2(0.,px.y));\n"
    "  vec3 mn=min(min(min(a,b),min(d,e)),c0),mx=max(max(max(a,b),max(d,e)),c0);\n"
    "  vec3 w=sqrt(clamp(min(mn,1.-mx)/max(mx,vec3(1e-4)),0.,1.))*(-k/mix(8.,5.,nit));\n"
    "  return clamp((c0+(a+b+d+e)*w)/(1.+4.*w),0.,1.);}\n"
    /* desfaz a densidade do centro: a distancia ao centro foi gravada em d(1+k)/(1+kd) */
    "float lugar(float x,float a,float b){float l=x<0.?a:b,d=min(abs(x)/l,1.);\n"
    "  return (a+sign(x)*l*d*(1.+centro)/(1.+centro*d))/(a+b);}\n"
    "vec3 linear(vec3 c){return mix(c/12.92,pow((c+.055)/1.055,vec3(2.4)),step(.04045,c));}\n"
    "void main(){vec4 t=olho==0?tans:tans.yxzw;\n"
    "  vec2 p=vec2(lugar(c.x,t.x,t.y),lugar(c.y,t.z,t.w));\n"
    "  vec2 onde=vec2((clamp(p.x,.001,.999)+float(olho))*.5,y0+min(p.y,.999)*alto);vec3 r=nitido(onde);\n"
#ifdef NEXO_FRAME
    "  r=frame_cor(r.x,onde*recorte);\n"
#endif
    /* fora da imagem: repete a beira e escurece em ~12 graus. Riscos esticados chamavam a atencao num giro rapido */
    "  vec2 f=max(vec2(c.x-t.y,c.y-t.w),vec2(-c.x-t.x,-c.y-t.z));float b=1.-smoothstep(0.,.24,max(f.x,f.y));\n"
    "  if(cor!=vec3(0.,1.,1.)){r=(r-.5)*cor.y+.5+cor.x;r=clamp(mix(vec3(dot(r,vec3(.2126,.7152,.0722))),r,cor.z),0.,1.);}\n"
    "  o=vec4(mix(r,linear(r),srgb)*luz*b,1.);}\n";

static const char *VS_PLACA =
    "uniform mat4 p,v;out vec2 c;\n"
    "void main(){vec2 a=vec2(gl_VertexID&1,gl_VertexID>>1);c=vec2(a.x,1.-a.y);\n"
    "  gl_Position=p*v*vec4((a.x-.5)*.6,(a.y-.5)*.15-.45,-1.2,1.);}\n";
static const char *FS_PLACA =
    "uniform sampler2D s;uniform float srgb;in vec2 c;out vec4 o;\n"
    "vec3 linear(vec3 c){return mix(c/12.92,pow((c+.055)/1.055,vec3(2.4)),step(.04045,c));}\n"
    "void main(){vec3 r=texture(s,c).rgb;o=vec4(mix(r,linear(r),srgb),1.);}\n";

static GLuint compilar(GLenum tipo, const char *a, const char *b, const char *c)
{
    const GLuint s = glCreateShader(tipo);
    const char *partes[3] = {a, b ? b : "", c ? c : ""};
    glShaderSource(s, 3, partes, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof log, NULL, log);
        LOGW("desenho: shader nao compilou: %s", log);
    }
    return s;
}

static GLuint programa(const char *vcab, const char *vs1, const char *vs2, const char *fcab, const char *fs1, const char *fs2)
{
    const GLuint p = glCreateProgram();
    const GLuint v = compilar(GL_VERTEX_SHADER, vcab, vs1, vs2), f = compilar(GL_FRAGMENT_SHADER, fcab, fs1, fs2);
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        LOGW("desenho: programa nao ligou: %s", log);
        return 0;
    }
    return p;
}

static GLuint s_le, s_im, s_pl, s_vao;
static struct { GLint s, recorte, cx; } u_le;
static struct { GLint p, v, giros, agora, tans, olho, cod, s, recorte, centro, alto, y0, nit, srgb, px, luz, fino, cor; } u_im;
static struct { GLint p, v, s, srgb; } u_pl;
static GLuint s_cod_tex, s_cod_fb, s_placa_tex;

/* -- as imagens que vieram do decodificador ----------------------------------------- */
#ifdef NEXO_FRAME
#define MAX_CACHE 32   /* the Frame's decoder uses more buffers */
#else
#define MAX_CACHE 12
#endif
static struct { AHardwareBuffer *hb; EGLImageKHR img; GLuint tex; } s_cache[MAX_CACHE];
static int s_ncache, s_atual = -1, s_prox_tirar;
static AImage *s_seguras[3];   /* solta cada imagem duas trocas depois: a GPU ja terminou com ela */
static int s_nseg;
static float s_recorte[2] = {1, 1};
static int s_tem;
static double s_ultimo;
static uint32_t s_geracao;

/* leitura do numero sem parar a GPU: pixel 1x1 copiado para um PBO e lido quadros depois */
#define NPBO 4
static struct { GLuint pbo; GLsync sync; double t; } s_pbo[NPBO];
static int s_ipbo;

/* copia do estado do PS5 para este quadro */
static float s_giros[128], s_tans[4];
static int s_formato;

static void apagar_entrada(int i)
{
    if (s_cache[i].img) p_apagar_img(eglGetCurrentDisplay(), s_cache[i].img);
    if (s_cache[i].tex) glDeleteTextures(1, &s_cache[i].tex);
    if (s_cache[i].hb) AHardwareBuffer_release(s_cache[i].hb);
    memset(&s_cache[i], 0, sizeof s_cache[i]);
}

void desenho_soltar_imagens(void)
{
    for (int i = 0; i < s_nseg; i++) AImage_delete(s_seguras[i]);
    s_nseg = 0;
    for (int i = 0; i < s_ncache; i++) apagar_entrada(i);
    s_ncache = 0;
    s_atual = -1;
    s_tem = 0;
}

int desenho_iniciar(void)
{
    p_cliente = (PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC)eglGetProcAddress("eglGetNativeClientBufferANDROID");
    p_criar_img = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    p_apagar_img = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
    p_alvo_img = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
    if (!p_cliente || !p_criar_img || !p_apagar_img || !p_alvo_img) {
        LOGW("desenho: faltam extensoes de imagem do EGL");
        return -1;
    }
    s_le = programa(CAB, VS_CHEIO, NULL, CAB_EXT, CODIGO, FS_LE);
    s_im = programa(CAB, VS_IMAGEM, NULL, CAB_EXT, FS_IMAGEM, NULL);
    s_pl = programa(CAB, VS_PLACA, NULL, CAB, FS_PLACA, NULL);
    if (!s_le || !s_im || !s_pl) return -1;
    u_le.s = glGetUniformLocation(s_le, "s");
    u_le.recorte = glGetUniformLocation(s_le, "recorte");
    u_le.cx = glGetUniformLocation(s_le, "cx");
#define U(n) u_im.n = glGetUniformLocation(s_im, #n)
    U(p); U(v); U(giros); U(agora); U(tans); U(olho); U(cod); U(s); U(recorte); U(centro); U(alto); U(y0); U(nit); U(srgb); U(px); U(luz); U(fino); U(cor);
#undef U
    u_pl.p = glGetUniformLocation(s_pl, "p");
    u_pl.v = glGetUniformLocation(s_pl, "v");
    u_pl.s = glGetUniformLocation(s_pl, "s");
    u_pl.srgb = glGetUniformLocation(s_pl, "srgb");
    glGenVertexArrays(1, &s_vao);

    /* o numero do quadro mostrado: 1x1, r = numero/255, g = 1 se valido */
    glGenTextures(1, &s_cod_tex);
    glBindTexture(GL_TEXTURE_2D, s_cod_tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 1, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glGenFramebuffers(1, &s_cod_fb);
    glBindFramebuffer(GL_FRAMEBUFFER, s_cod_fb);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_cod_tex, 0);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    for (int i = 0; i < NPBO; i++) {
        glGenBuffers(1, &s_pbo[i].pbo);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, s_pbo[i].pbo);
        glBufferData(GL_PIXEL_PACK_BUFFER, 4, NULL, GL_STREAM_READ);
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);

    glGenTextures(1, &s_placa_tex);
    glBindTexture(GL_TEXTURE_2D, s_placa_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return 0;
}

static int entrada(AHardwareBuffer *hb)
{
    for (int i = 0; i < s_ncache; i++)
        if (s_cache[i].hb == hb) return i;
    int i = s_ncache < MAX_CACHE ? s_ncache++ : -1;
    if (i < 0) {   /* cheio (nao devia): troca uma que nao esta na tela */
        i = s_prox_tirar++ % MAX_CACHE;
        if (i == s_atual) i = s_prox_tirar++ % MAX_CACHE;
        apagar_entrada(i);
    }
    const EGLint att[] = {EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
    EGLClientBuffer cb = p_cliente(hb);
    EGLImageKHR img = cb ? p_criar_img(eglGetCurrentDisplay(), EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, cb, att) : EGL_NO_IMAGE_KHR;
    if (img == EGL_NO_IMAGE_KHR) {
        LOGW("desenho: EGLImage nao abriu (0x%x)", eglGetError());
        if (i == s_ncache - 1) s_ncache--;
        return -1;
    }
    AHardwareBuffer_acquire(hb);
    s_cache[i].hb = hb;
    s_cache[i].img = img;
    glGenTextures(1, &s_cache[i].tex);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, s_cache[i].tex);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return i;
}

/* o numero lido de um quadro: atraso da cabeca ao desenho e quanto o giro corrige */
static void anotar_codigo(const uint8_t px[4], double t, const float cabeca[4])
{
    pthread_mutex_lock(&g_ps5.trava);
    const desenho_t *d = px[1] ? &g_ps5.desenhos[px[0] & 31] : NULL;
    const envio_t *e = d && d->tem && d->codigo == px[0] ? &g_ps5.envios[d->seq & 255] : NULL;
    float atraso = -1, corr = -1;
    if (e && e->seq == d->seq && e->t > 0) atraso = (float)(t - e->t);
    if (d && d->tem && cabeca) {
        const float *g = g_ps5.giros + 4 * (px[0] & 31);
        float p = fabsf(g[0] * cabeca[0] + g[1] * cabeca[1] + g[2] * cabeca[2] + g[3] * cabeca[3]);
        if (p > 1) p = 1;
        corr = 2.0f * acosf(p) * 57.29578f;
    }
    pthread_mutex_unlock(&g_ps5.trava);
    pthread_mutex_lock(&g_med.trava);
    if (atraso >= 0) amostra(&g_med.atraso, atraso);
    if (corr >= 0) amostra(&g_med.corr, corr);
    pthread_mutex_unlock(&g_med.trava);
    if (atraso >= 0) { atomic_fetch_add(&g_med.t_atraso, (uint32_t)(atraso * 10)); atomic_fetch_add(&g_med.t_natraso, 1); }
    if (atraso < 0) atomic_fetch_add(&g_med.sem_codigo, 1);
}

static void ler_pbos(const float cabeca[4])
{
    for (int i = 0; i < NPBO; i++) {
        if (!s_pbo[i].sync) continue;
        const GLenum r = glClientWaitSync(s_pbo[i].sync, 0, 0);
        if (r != GL_ALREADY_SIGNALED && r != GL_CONDITION_SATISFIED) continue;
        glDeleteSync(s_pbo[i].sync);
        s_pbo[i].sync = 0;
        glBindBuffer(GL_PIXEL_PACK_BUFFER, s_pbo[i].pbo);
        const uint8_t *m = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, 4, GL_MAP_READ_BIT);
        if (m) {
            uint8_t px[4];
            memcpy(px, m, 4);
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
            anotar_codigo(px, s_pbo[i].t, cabeca);
        }
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
}

/* a luz da imagem anda devagar: um jogo novo surge do escuro, a queda escurece e a volta clareia */
static float s_luz, s_luz_alvo = 1;
static void clarear(double agora)
{
    static double antes;
    const float dt = antes ? (float)(agora - antes) : 0;
    antes = agora;
    s_luz += (s_luz_alvo - s_luz) * (1.0f - expf(-(dt < 100 ? dt : 100) / 220.0f));
    if (fabsf(s_luz - s_luz_alvo) <= 0.004f) s_luz = s_luz_alvo;
}

/* uma vez por quadro do Quest, antes de desenhar os olhos */
void desenho_novo_quadro(double agora, const float cabeca[4])
{
    pthread_mutex_lock(&g_ps5.trava);
    memcpy(s_giros, g_ps5.giros, sizeof s_giros);
    memcpy(s_tans, g_ps5.tans, sizeof s_tans);
    s_formato = g_ps5.formato;
    pthread_mutex_unlock(&g_ps5.trava);
    ler_pbos(cabeca);

    clarear(agora);
    const uint32_t ger = video_geracao_leitor();
    extern _Atomic uint32_t g_prontos;
    extern int g_falhou, g_falha_cod;
    static uint32_t s_pegos;
    if (ger != s_geracao) { s_geracao = ger; s_tem = 0; s_pegos = atomic_load(&g_prontos); }
    AImageReader *r = video_leitor();
    AImage *im = NULL;
    /* Como a pagina: um quadro novo por desenho, o mais antigo da fila. Dois que chegam juntos (Wi-Fi em rajada)
       viram dois desenhos seguidos em vez de um pulado. So se a fila passar de 2 pula para o mais novo. */
    (void)s_pegos;
#ifdef NEXO_FRAME
    static ritmo_t ritmo;
    static double mostrou;
    extern double g_batida_ms, g_passo_ms;
    if (!r) return;
    if (g_aj.ritmo && !ritmo_agora(&ritmo, agora, g_batida_ms, g_passo_ms, video_esperando())) return;
    if (!(im = video_proxima_imagem())) return;
    video_vao(1, agora - mostrou);
    mostrou = agora;
#else
    if (!r || !(im = video_proxima_imagem())) return;
#endif
    AHardwareBuffer *hb = NULL;
    if (AImage_getHardwareBuffer(im, &hb) != AMEDIA_OK || !hb) { AImage_delete(im); return; }
    const int i = entrada(hb);
    if (i < 0) { AImage_delete(im); return; }
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, s_cache[i].tex);
    p_alvo_img(GL_TEXTURE_EXTERNAL_OES, (GLeglImageOES)s_cache[i].img);
    AImageCropRect rc;
    AHardwareBuffer_Desc ds;
    AHardwareBuffer_describe(hb, &ds);
    if (AImage_getCropRect(im, &rc) == AMEDIA_OK && rc.right > 0 && rc.bottom > 0 && ds.width && ds.height) {
        s_recorte[0] = (float)rc.right / (float)ds.width;
        s_recorte[1] = (float)rc.bottom / (float)ds.height;
    }
    if (s_nseg == 3) {
        AImage_delete(s_seguras[0]);
        memmove(s_seguras, s_seguras + 1, 2 * sizeof(AImage *));
        s_nseg = 2;
    }
    s_seguras[s_nseg++] = im;
    s_atual = i;
    if (!s_tem || agora - s_ultimo > 20000) s_luz = 0;   /* outro jogo, ou faz tempo */
    s_luz_alvo = 1;
    s_tem = 1;
    s_ultimo = agora;
    atomic_fetch_add(&g_med.mostrados, 1);
    atomic_fetch_add(&g_med.t_mostrados, 1);

    /* acha o numero do quadro (faixa de cima) uma vez, para os dois olhos e para medir */
    glBindFramebuffer(GL_FRAMEBUFFER, s_cod_fb);
    glViewport(0, 0, 1, 1);
    glUseProgram(s_le);
    glBindVertexArray(s_vao);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, s_cache[i].tex);
    glUniform1i(u_le.s, 0);
    glUniform2f(u_le.recorte, s_recorte[0], s_recorte[1]);
    glUniform1f(u_le.cx, 36.0f);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    const int k = s_ipbo++ % NPBO;
    if (s_pbo[k].sync) glDeleteSync(s_pbo[k].sync);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, s_pbo[k].pbo);
    glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, 0);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    s_pbo[k].sync = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    s_pbo[k].t = agora;
}

/* a conexao caiu no meio do jogo: a ultima imagem continua, escurecida, atras do aviso */
int desenho_congelar(int sim)
{
    if (sim) s_luz_alvo = 0.35f;
    return s_atual >= 0 && s_cache[s_atual].img != NULL;
}
int desenho_mudando(void) { return fabsf(s_luz - s_luz_alvo) > 0.004f; }   /* a luz ainda anda: redesenhar todo quadro */
double desenho_silencio(double agora) { return s_tem ? agora - s_ultimo : 1e9; }   /* ms desde a ultima imagem */
int desenho_chegou(double agora) { return s_tem && s_ultimo == agora; }   /* entrou imagem nova neste quadro do Quest */
int desenho_tem_video(double agora) { return s_tem && s_atual >= 0 && agora - s_ultimo < 1000; }

/* p: projecao do olho; v: so o giro do mundo para o olho (3x3, por colunas); agora: giro do olho (x,y,z,w) */
void desenho_imagem(int olho, const float p[16], const float v[9], const float agora[4])
{
    if (s_atual < 0) return;
    glUseProgram(s_im);
    glBindVertexArray(s_vao);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, s_cache[s_atual].tex);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, s_cod_tex);
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(u_im.s, 0);
    glUniform1i(u_im.cod, 1);
    glUniformMatrix4fv(u_im.p, 1, GL_FALSE, p);
    glUniformMatrix3fv(u_im.v, 1, GL_FALSE, v);
    glUniform4fv(u_im.giros, 32, s_giros);
    glUniform4fv(u_im.agora, 1, agora);
    glUniform4fv(u_im.tans, 1, s_tans);
    glUniform1i(u_im.olho, olho);
    glUniform2f(u_im.recorte, s_recorte[0], s_recorte[1]);
    glUniform1f(u_im.centro, s_formato ? (float)(s_formato - 1) / 100.0f : 0.0f);
    glUniform1f(u_im.y0, 0.05f);
    glUniform1f(u_im.alto, s_formato ? 0.95f : 8.0f / 9.0f);
    float cor[3];
    ajuste_cor(cor);
    glUniform3fv(u_im.cor, 1, cor);
    glUniform1f(u_im.nit, ajuste_nitidez());
    glUniform1f(u_im.luz, s_luz);
    glUniform1f(u_im.fino, 1.0f);
    /* a imagem ja vem em sRGB: gravar como esta poupa a conta de ida (3 potencias por ponto) e a de volta */
    static int direto = -1;
    if (direto < 0) {
        const char *x = (const char *)glGetString(GL_EXTENSIONS);
        direto = g_saida_srgb && x && strstr(x, "GL_EXT_sRGB_write_control") != NULL;
        LOGI("desenho: gravar sRGB direto: %s", direto ? "sim" : "nao");
    }
    glUniform1f(u_im.srgb, g_saida_srgb && !direto ? 1.0f : 0.0f);
    const int w = video_largura(), h = video_altura();
    glUniform2f(u_im.px, 1.0f / (float)(w ? w : 1920), 1.0f / (float)(h ? h : 1080));
    if (direto) glDisable(0x8DB9);   /* GL_FRAMEBUFFER_SRGB_EXT */
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    if (direto) glEnable(0x8DB9);
}

#define PLACA_W 512
#define PLACA_H 128
void desenho_placa_texto(const char *const *linhas, int n)
{
    static uint32_t px[PLACA_W * PLACA_H];
    letras_pintar(px, PLACA_W, PLACA_H, linhas, n);
    glBindTexture(GL_TEXTURE_2D, s_placa_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, PLACA_W, PLACA_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
}

/* a placa presa ao olhar, 1,2 m a frente e um pouco abaixo; v = do espaco da cabeca para o olho */
void desenho_placa(const float p[16], const float v[16])
{
    glUseProgram(s_pl);
    glBindVertexArray(s_vao);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_placa_tex);
    glUniform1i(u_pl.s, 0);
    glUniformMatrix4fv(u_pl.p, 1, GL_FALSE, p);
    glUniformMatrix4fv(u_pl.v, 1, GL_FALSE, v);
    glUniform1f(u_pl.srgb, g_saida_srgb ? 1.0f : 0.0f);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}
