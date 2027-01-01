/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * O pincel do menu: desenha com o Canvas do proprio Android (por JNI) num Bitmap,
 * que vira textura do GL. Letras com a fonte do sistema do Quest; capas PNG abertas
 * pelo BitmapFactory. Nada de fonte ou biblioteca de terceiros. Codigo nosso. */
#include "nexo.h"

#include <android/bitmap.h>
#include <jni.h>
#include <string.h>

static JavaVM *s_vm;
static JNIEnv *E;
static jobject s_bmp, s_canvas, s_paint, s_path_cw, s_fill, s_stroke;
static jobject s_fontes[3];   /* leve, normal, media */
static int s_w, s_h;
static float s_k = 1;         /* escala: unidades do desenho -> pixels */
static struct {
    jclass canvas, paint, path, rectf, bitmap, bf, typeface;
    jmethodID rrect, rect, circle, line, text, save, restore, clip, draw_bmp, translate;
    jmethodID set_color, set_size, set_face, set_style, set_stroke, measure, set_alpha, set_filter;
    jmethodID path_new, path_rr, rectf_new, erase, bmp_w, bmp_h, decode, recycle;
} J;

static jclass classe(const char *n)
{
    jclass c = (*E)->FindClass(E, n);
    jclass g = c ? (*E)->NewGlobalRef(E, c) : NULL;
    if (c) (*E)->DeleteLocalRef(E, c);
    return g;
}

int tela_iniciar(JavaVM *vm, int w, int h, float escala)
{
    s_vm = vm;
    if ((*vm)->AttachCurrentThread(vm, &E, NULL) != JNI_OK) return -1;
    s_w = (int)(w * escala);
    s_h = (int)(h * escala);
    s_k = escala;
    J.canvas = classe("android/graphics/Canvas");
    J.paint = classe("android/graphics/Paint");
    J.path = classe("android/graphics/Path");
    J.rectf = classe("android/graphics/RectF");
    J.bitmap = classe("android/graphics/Bitmap");
    J.bf = classe("android/graphics/BitmapFactory");
    J.typeface = classe("android/graphics/Typeface");
    if (!J.canvas || !J.paint || !J.path || !J.rectf || !J.bitmap || !J.bf || !J.typeface) {
        LOGW("tela: classes do Android faltando");
        return -1;
    }
#define M(c, v, n, s) J.v = (*E)->GetMethodID(E, J.c, n, s)
    M(canvas, rrect, "drawRoundRect", "(FFFFFFLandroid/graphics/Paint;)V");
    M(canvas, rect, "drawRect", "(FFFFLandroid/graphics/Paint;)V");
    M(canvas, circle, "drawCircle", "(FFFLandroid/graphics/Paint;)V");
    M(canvas, line, "drawLine", "(FFFFLandroid/graphics/Paint;)V");
    M(canvas, text, "drawText", "(Ljava/lang/String;FFLandroid/graphics/Paint;)V");
    M(canvas, save, "save", "()I");
    M(canvas, restore, "restore", "()V");
    M(canvas, clip, "clipPath", "(Landroid/graphics/Path;)Z");
    M(canvas, translate, "translate", "(FF)V");
    M(canvas, draw_bmp, "drawBitmap", "(Landroid/graphics/Bitmap;Landroid/graphics/Rect;Landroid/graphics/RectF;Landroid/graphics/Paint;)V");
    M(paint, set_color, "setColor", "(I)V");
    M(paint, set_alpha, "setAlpha", "(I)V");
    M(paint, set_size, "setTextSize", "(F)V");
    M(paint, set_face, "setTypeface", "(Landroid/graphics/Typeface;)Landroid/graphics/Typeface;");
    M(paint, set_style, "setStyle", "(Landroid/graphics/Paint$Style;)V");
    M(paint, set_stroke, "setStrokeWidth", "(F)V");
    M(paint, set_filter, "setFilterBitmap", "(Z)V");
    M(paint, measure, "measureText", "(Ljava/lang/String;)F");
    M(path, path_new, "<init>", "()V");
    M(path, path_rr, "addRoundRect", "(Landroid/graphics/RectF;FFLandroid/graphics/Path$Direction;)V");
    M(rectf, rectf_new, "<init>", "(FFFF)V");
    M(bitmap, erase, "eraseColor", "(I)V");
    M(bitmap, bmp_w, "getWidth", "()I");
    M(bitmap, bmp_h, "getHeight", "()I");
    M(bitmap, recycle, "recycle", "()V");
#undef M
    J.decode = (*E)->GetStaticMethodID(E, J.bf, "decodeByteArray", "([BII)Landroid/graphics/Bitmap;");

    jclass cfg = (*E)->FindClass(E, "android/graphics/Bitmap$Config");
    jobject argb = (*E)->GetStaticObjectField(E, cfg, (*E)->GetStaticFieldID(E, cfg, "ARGB_8888", "Landroid/graphics/Bitmap$Config;"));
    jmethodID criar = (*E)->GetStaticMethodID(E, J.bitmap, "createBitmap", "(IILandroid/graphics/Bitmap$Config;)Landroid/graphics/Bitmap;");
    s_bmp = (*E)->NewGlobalRef(E, (*E)->CallStaticObjectMethod(E, J.bitmap, criar, s_w, s_h, argb));
    jmethodID novo_c = (*E)->GetMethodID(E, J.canvas, "<init>", "(Landroid/graphics/Bitmap;)V");
    s_canvas = (*E)->NewGlobalRef(E, (*E)->NewObject(E, J.canvas, novo_c, s_bmp));
    jmethodID novo_p = (*E)->GetMethodID(E, J.paint, "<init>", "(I)V");
    s_paint = (*E)->NewGlobalRef(E, (*E)->NewObject(E, J.paint, novo_p, 1 | 128));   /* ANTI_ALIAS | SUBPIXEL_TEXT */
    jclass dir = (*E)->FindClass(E, "android/graphics/Path$Direction");
    s_path_cw = (*E)->NewGlobalRef(E, (*E)->GetStaticObjectField(E, dir, (*E)->GetStaticFieldID(E, dir, "CW", "Landroid/graphics/Path$Direction;")));
    jclass est = (*E)->FindClass(E, "android/graphics/Paint$Style");
    s_fill = (*E)->NewGlobalRef(E, (*E)->GetStaticObjectField(E, est, (*E)->GetStaticFieldID(E, est, "FILL", "Landroid/graphics/Paint$Style;")));
    s_stroke = (*E)->NewGlobalRef(E, (*E)->GetStaticObjectField(E, est, (*E)->GetStaticFieldID(E, est, "STROKE", "Landroid/graphics/Paint$Style;")));
    jmethodID criar_f = (*E)->GetStaticMethodID(E, J.typeface, "create", "(Ljava/lang/String;I)Landroid/graphics/Typeface;");
    const char *nomes[3] = {"sans-serif-light", "sans-serif", "sans-serif-medium"};
    for (int i = 0; i < 3; i++) {
        jstring n = (*E)->NewStringUTF(E, nomes[i]);
        s_fontes[i] = (*E)->NewGlobalRef(E, (*E)->CallStaticObjectMethod(E, J.typeface, criar_f, n, 0));
        (*E)->DeleteLocalRef(E, n);
    }
    (*E)->CallVoidMethod(E, s_paint, J.set_filter, JNI_TRUE);
    if ((*E)->ExceptionCheck(E)) {
        (*E)->ExceptionDescribe(E);
        (*E)->ExceptionClear(E);
        LOGW("tela: excecao ao preparar");
        return -1;
    }
    LOGI("tela: pincel pronto, %dx%d", s_w, s_h);
    return 0;
}

int tela_largura_px(void) { return s_w; }
int tela_altura_px(void) { return s_h; }

static void cor(uint32_t argb) { (*E)->CallVoidMethod(E, s_paint, J.set_color, (jint)argb); }
static void cheio(void) { (*E)->CallVoidMethod(E, s_paint, J.set_style, s_fill); }

void tela_limpar(void)
{
    (*E)->PushLocalFrame(E, 64);
    (*E)->CallVoidMethod(E, s_bmp, J.erase, 0);
}

void tela_retangulo(float x, float y, float w, float h, float r, uint32_t argb)
{
    cheio();
    cor(argb);
    const float k = s_k;
    if (r > 0) (*E)->CallVoidMethod(E, s_canvas, J.rrect, x * k, y * k, (x + w) * k, (y + h) * k, r * k, r * k, s_paint);
    else (*E)->CallVoidMethod(E, s_canvas, J.rect, x * k, y * k, (x + w) * k, (y + h) * k, s_paint);
}

/* de uma cor a outra, da esquerda para a direita ou de cima para baixo */
void tela_degrade(float x, float y, float w, float h, int em_pe, uint32_t de, uint32_t ate)
{
    static jclass lg;
    static jmethodID novo, por_;
    static jobject grampo;
    if (!lg) {
        lg = classe("android/graphics/LinearGradient");
        jclass tm = (*E)->FindClass(E, "android/graphics/Shader$TileMode");
        grampo = (*E)->NewGlobalRef(E, (*E)->GetStaticObjectField(E, tm, (*E)->GetStaticFieldID(E, tm, "CLAMP", "Landroid/graphics/Shader$TileMode;")));
        novo = (*E)->GetMethodID(E, lg, "<init>", "(FFFFIILandroid/graphics/Shader$TileMode;)V");
        por_ = (*E)->GetMethodID(E, J.paint, "setShader", "(Landroid/graphics/Shader;)Landroid/graphics/Shader;");
    }
    const float k = s_k;
    jobject g = (*E)->NewObject(E, lg, novo, x * k, y * k, (em_pe ? x : x + w) * k, (em_pe ? y + h : y) * k, (jint)de, (jint)ate, grampo);
    cheio();
    cor(0xffffffffu);
    (*E)->DeleteLocalRef(E, (*E)->CallObjectMethod(E, s_paint, por_, g));
    (*E)->CallVoidMethod(E, s_canvas, J.rect, x * k, y * k, (x + w) * k, (y + h) * k, s_paint);
    (*E)->CallObjectMethod(E, s_paint, por_, NULL);
    (*E)->DeleteLocalRef(E, g);
}

void tela_contorno(float x, float y, float w, float h, float r, float grossura, uint32_t argb)
{
    (*E)->CallVoidMethod(E, s_paint, J.set_style, s_stroke);
    (*E)->CallVoidMethod(E, s_paint, J.set_stroke, grossura * s_k);
    cor(argb);
    const float k = s_k;
    (*E)->CallVoidMethod(E, s_canvas, J.rrect, x * k, y * k, (x + w) * k, (y + h) * k, r * k, r * k, s_paint);
    cheio();
}

void tela_circulo(float x, float y, float r, uint32_t argb, float grossura)
{
    if (grossura > 0) {
        (*E)->CallVoidMethod(E, s_paint, J.set_style, s_stroke);
        (*E)->CallVoidMethod(E, s_paint, J.set_stroke, grossura * s_k);
    } else {
        cheio();
    }
    cor(argb);
    (*E)->CallVoidMethod(E, s_canvas, J.circle, x * s_k, y * s_k, r * s_k, s_paint);
    cheio();
}

void tela_linha(float x0, float y0, float x1, float y1, float grossura, uint32_t argb)
{
    (*E)->CallVoidMethod(E, s_paint, J.set_stroke, grossura * s_k);
    cor(argb);
    (*E)->CallVoidMethod(E, s_canvas, J.line, x0 * s_k, y0 * s_k, x1 * s_k, y1 * s_k, s_paint);
}

void tela_poligono(const float *xy, int n, uint32_t argb, float grossura)
{
    static jmethodID vai, reta, fecha, desenha;
    if (!vai) {
        vai = (*E)->GetMethodID(E, J.path, "moveTo", "(FF)V");
        reta = (*E)->GetMethodID(E, J.path, "lineTo", "(FF)V");
        fecha = (*E)->GetMethodID(E, J.path, "close", "()V");
        desenha = (*E)->GetMethodID(E, J.canvas, "drawPath", "(Landroid/graphics/Path;Landroid/graphics/Paint;)V");
    }
    jobject p = (*E)->NewObject(E, J.path, J.path_new);
    for (int i = 0; i < n; i++) (*E)->CallVoidMethod(E, p, i ? reta : vai, xy[2 * i] * s_k, xy[2 * i + 1] * s_k);
    (*E)->CallVoidMethod(E, p, fecha);
    cheio();
    if (grossura > 0) {
        (*E)->CallVoidMethod(E, s_paint, J.set_style, s_stroke);
        (*E)->CallVoidMethod(E, s_paint, J.set_stroke, grossura * s_k);
    }
    cor(argb);
    (*E)->CallVoidMethod(E, s_canvas, desenha, p, s_paint);
    cheio();
    (*E)->DeleteLocalRef(E, p);
}

/* -- o navegador do Quest (a pagina de apoio), so quando a pessoa clica ------------------------ */
static jobject s_atividade;
void tela_atividade(void *atividade) { s_atividade = (jobject)atividade; }
int tela_abrir_link(const char *url)
{
    if (!E || !s_atividade) return -1;
    (*E)->PushLocalFrame(E, 16);
    int r = -1;
    jclass uri = (*E)->FindClass(E, "android/net/Uri"), in = (*E)->FindClass(E, "android/content/Intent");
    if (uri && in) {
        jobject u = (*E)->CallStaticObjectMethod(E, uri, (*E)->GetStaticMethodID(E, uri, "parse", "(Ljava/lang/String;)Landroid/net/Uri;"), (*E)->NewStringUTF(E, url));
        jobject i = (*E)->NewObject(E, in, (*E)->GetMethodID(E, in, "<init>", "(Ljava/lang/String;Landroid/net/Uri;)V"), (*E)->NewStringUTF(E, "android.intent.action.VIEW"), u);
        (*E)->CallObjectMethod(E, i, (*E)->GetMethodID(E, in, "addFlags", "(I)Landroid/content/Intent;"), (jint)0x10000000);   /* NEW_TASK */
        (*E)->CallVoidMethod(E, s_atividade, (*E)->GetMethodID(E, (*E)->GetObjectClass(E, s_atividade), "startActivity", "(Landroid/content/Intent;)V"), i);
        r = 0;
    }
    if ((*E)->ExceptionCheck(E)) { (*E)->ExceptionClear(E); r = -1; }
    (*E)->PopLocalFrame(E, NULL);
    LOGI("navegador: %s", r ? "nao abriu" : "aberto");
    return r;
}

static void fonte(float tam, int peso)
{
    (*E)->CallVoidMethod(E, s_paint, J.set_size, tam * s_k);
    jobject old = (*E)->CallObjectMethod(E, s_paint, J.set_face, s_fontes[peso < 0 ? 0 : peso > 2 ? 2 : peso]);
    if (old) (*E)->DeleteLocalRef(E, old);
}

float tela_medir(const char *t, float tam, int peso)
{
    fonte(tam, peso);
    jstring s = (*E)->NewStringUTF(E, t);
    const float w = (*E)->CallFloatMethod(E, s_paint, J.measure, s) / s_k;
    (*E)->DeleteLocalRef(E, s);
    return w;
}

/* alinha: 0 esquerda, 1 centro, 2 direita; y = linha de base */
float tela_texto(const char *t, float x, float y, float tam, int peso, uint32_t argb, int alinha)
{
    if (!t || !*t) return 0;
    cheio();
    fonte(tam, peso);
    cor(argb);
    jstring s = (*E)->NewStringUTF(E, t);
    const float w = (*E)->CallFloatMethod(E, s_paint, J.measure, s) / s_k;
    const float x0 = alinha == 1 ? x - w / 2 : alinha == 2 ? x - w : x;
    (*E)->CallVoidMethod(E, s_canvas, J.text, s, x0 * s_k, y * s_k, s_paint);
    (*E)->DeleteLocalRef(E, s);
    return w;
}

void *tela_abrir_png(const uint8_t *png, size_t n)
{
    if (!png || n < 8) return NULL;
    jbyteArray a = (*E)->NewByteArray(E, (jsize)n);
    (*E)->SetByteArrayRegion(E, a, 0, (jsize)n, (const jbyte *)png);
    jobject b = (*E)->CallStaticObjectMethod(E, J.bf, J.decode, a, 0, (jint)n);
    (*E)->DeleteLocalRef(E, a);
    if ((*E)->ExceptionCheck(E)) { (*E)->ExceptionClear(E); b = NULL; }
    if (!b) return NULL;
    jobject g = (*E)->NewGlobalRef(E, b);
    (*E)->DeleteLocalRef(E, b);
    return g;
}

void tela_imagem(void *img, float x, float y, float w, float h, float r, int opaco)
{
    if (!img) return;
    const float k = s_k;
    (*E)->CallIntMethod(E, s_canvas, J.save);
    jobject dst = (*E)->NewObject(E, J.rectf, J.rectf_new, x * k, y * k, (x + w) * k, (y + h) * k);
    if (r > 0) {
        jobject p = (*E)->NewObject(E, J.path, J.path_new);
        (*E)->CallVoidMethod(E, p, J.path_rr, dst, r * k, r * k, s_path_cw);
        (*E)->CallBooleanMethod(E, s_canvas, J.clip, p);
        (*E)->DeleteLocalRef(E, p);
    }
    cor(0xffffffffu);
    (*E)->CallVoidMethod(E, s_paint, J.set_alpha, (jint)(opaco < 0 ? 0 : opaco > 255 ? 255 : opaco));
    (*E)->CallVoidMethod(E, s_canvas, J.draw_bmp, (jobject)img, NULL, dst, s_paint);
    (*E)->CallVoidMethod(E, s_canvas, J.restore);
    (*E)->DeleteLocalRef(E, dst);
}

/* preenche o retangulo inteiro sem deformar: a imagem cresce ate cobrir e o que sobra e cortado */
void tela_imagem_cobrir(void *img, float x, float y, float w, float h, float r, int opaco)
{
    if (!img) return;
    const float iw = (float)(*E)->CallIntMethod(E, (jobject)img, J.bmp_w), ih = (float)(*E)->CallIntMethod(E, (jobject)img, J.bmp_h);
    if (iw < 1 || ih < 1) return;
    const float k = s_k, esc = w / iw > h / ih ? w / iw : h / ih;
    const float dw = iw * esc, dh = ih * esc, dx = x + (w - dw) / 2, dy = y + (h - dh) / 2;
    (*E)->CallIntMethod(E, s_canvas, J.save);
    jobject corte = (*E)->NewObject(E, J.rectf, J.rectf_new, x * k, y * k, (x + w) * k, (y + h) * k);
    jobject p = (*E)->NewObject(E, J.path, J.path_new);
    (*E)->CallVoidMethod(E, p, J.path_rr, corte, r * k, r * k, s_path_cw);
    (*E)->CallBooleanMethod(E, s_canvas, J.clip, p);
    jobject dst = (*E)->NewObject(E, J.rectf, J.rectf_new, dx * k, dy * k, (dx + dw) * k, (dy + dh) * k);
    cor(0xffffffffu);
    (*E)->CallVoidMethod(E, s_paint, J.set_alpha, (jint)(opaco < 0 ? 0 : opaco > 255 ? 255 : opaco));
    (*E)->CallVoidMethod(E, s_canvas, J.draw_bmp, (jobject)img, NULL, dst, s_paint);
    (*E)->CallVoidMethod(E, s_canvas, J.restore);
    (*E)->DeleteLocalRef(E, dst);
    (*E)->DeleteLocalRef(E, p);
    (*E)->DeleteLocalRef(E, corte);
}

/* Abre um PNG grande fora da linha do desenho (uma arte de fundo em 4K leva centenas de ms: na linha do desenho a
 * imagem do visor travaria). Reduz pela metade ate o lado maior caber em max_lado. */
void *tela_abrir_png_fora(const uint8_t *png, size_t n, int max_lado)
{
    if (!s_vm || !J.bf || !png || n < 32) return NULL;
    JNIEnv *e = NULL;
    if ((*s_vm)->AttachCurrentThread(s_vm, &e, NULL) != JNI_OK || !e) return NULL;
    const unsigned w = (unsigned)png[16] << 24 | (unsigned)png[17] << 16 | (unsigned)png[18] << 8 | png[19];
    const unsigned h = (unsigned)png[20] << 24 | (unsigned)png[21] << 16 | (unsigned)png[22] << 8 | png[23];
    int amostra = 1;
    while (max_lado > 0 && (int)((w > h ? w : h) / (unsigned)amostra) > max_lado && amostra < 16) amostra *= 2;
    void *g = NULL;
    if ((*e)->PushLocalFrame(e, 16) != 0) return NULL;
    jclass oc = (*e)->FindClass(e, "android/graphics/BitmapFactory$Options");
    jmethodID novo = oc ? (*e)->GetMethodID(e, oc, "<init>", "()V") : NULL;
    jfieldID campo = oc ? (*e)->GetFieldID(e, oc, "inSampleSize", "I") : NULL;
    jmethodID dec = (*e)->GetStaticMethodID(e, J.bf, "decodeByteArray", "([BIILandroid/graphics/BitmapFactory$Options;)Landroid/graphics/Bitmap;");
    jobject op = novo ? (*e)->NewObject(e, oc, novo) : NULL;
    jbyteArray a = (*e)->NewByteArray(e, (jsize)n);
    if (op && campo && dec && a) {
        (*e)->SetIntField(e, op, campo, amostra);
        (*e)->SetByteArrayRegion(e, a, 0, (jsize)n, (const jbyte *)png);
        jobject b = (*e)->CallStaticObjectMethod(e, J.bf, dec, a, 0, (jint)n, op);
        if (!(*e)->ExceptionCheck(e) && b) g = (*e)->NewGlobalRef(e, b);
    }
    if ((*e)->ExceptionCheck(e)) (*e)->ExceptionClear(e);
    (*e)->PopLocalFrame(e, NULL);
    LOGI("tela: arte de fundo %ux%u, reduzida %d vez(es): %s", w, h, amostra, g ? "aberta" : "NAO abriu");
    return g;
}

void tela_soltar_fora(void *img)
{
    JNIEnv *e = NULL;
    if (!img || !s_vm || (*s_vm)->AttachCurrentThread(s_vm, &e, NULL) != JNI_OK || !e) return;
    (*e)->CallVoidMethod(e, (jobject)img, J.recycle);
    if ((*e)->ExceptionCheck(e)) (*e)->ExceptionClear(e);
    (*e)->DeleteGlobalRef(e, (jobject)img);
}

void tela_enviar_parte(unsigned tex, float w, float h)
{
    void *px = NULL;
    if ((*E)->ExceptionCheck(E)) { (*E)->ExceptionDescribe(E); (*E)->ExceptionClear(E); }
    if (AndroidBitmap_lockPixels(E, s_bmp, &px) == 0 && px) {
        AndroidBitmapInfo i;
        AndroidBitmap_getInfo(E, s_bmp, &i);
        tela_subir_parte(tex, px, (int)i.stride / 4, (int)(w * s_k), (int)(h * s_k));
        AndroidBitmap_unlockPixels(E, s_bmp);
    }
    (*E)->PopLocalFrame(E, NULL);
}

/* manda os pixels para a textura (RGBA pre-multiplicado) */
void tela_enviar(unsigned tex)
{
    void *px = NULL;
    if ((*E)->ExceptionCheck(E)) { (*E)->ExceptionDescribe(E); (*E)->ExceptionClear(E); }
    if (AndroidBitmap_lockPixels(E, s_bmp, &px) == 0 && px) {
        tela_subir_textura(tex, px, s_w, s_h);
        AndroidBitmap_unlockPixels(E, s_bmp);
    }
    (*E)->PopLocalFrame(E, NULL);
}
