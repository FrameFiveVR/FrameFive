# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
"""Gera src/app_vr.c e ajusta o desenhista a partir do PS5VR 88a7dd3 (referencias/, so leitura).
Cada troca tem que casar exatamente uma vez; se o PS5VR mudar, o script para."""
from pathlib import Path
R = Path(__file__).resolve().parents[2]
A = R / 'referencias/PS5VR/app'
F = R / 'fantasma'

def one(s, a):
    assert s.count(a) == 1, (s.count(a), a)
    return s.index(a)
def sub(s, a, b):
    one(s, a); return s.replace(a, b)
def cut(s, a, b, new):
    i = one(s, a); j = s.index(b, i)
    return s[:i] + new + s[j:]

s = (A / 'src/app_vr.c').read_text(encoding='utf-8')
s = '''/* DERIVADO de PS5VR app/src/app_vr.c (commit 88a7dd3, GPL-3.0-or-later), por
 * ferramentas/adaptar_ps5vr.py. Mudancas: as funcoes do headset e a porta 32
 * sao as do fantasma.c; nenhuma biblioteca da Sony e carregada; a busca por
 * enderecos, e a camera sairam; os controles e seus motores sao os do fantasma.c. */
''' + s
s = sub(s, '#include <libavutil/base64.h>\n#include <libavutil/mem.h>\n#include <libavutil/sha.h>\n', '')
s = sub(s, '#include "app_passthrough_timing.h"\n', '#include "app_passthrough_timing.h"\n#include "fantasma.h"\n')
s = sub(s, 'typedef struct { uint64_t size, align; } SizeAlign;', 'typedef fan_size_align SizeAlign;')
s = sub(s, '/* -- module loading ---', ''.join('#define %s fan_%s\n' % (n, n) for n in (
    'sceVideoOutOpen', 'sceVideoOutClose', 'sceVideoOutSetBufferAttribute2', 'sceVideoOutRegisterBuffers2',
    'sceVideoOutUnregisterBuffers', 'sceVideoOutSubmitFlip', 'sceVideoOutConfigureOutput',
    'scePadOpen', 'scePadVrControllerReadState')) + '\n/* -- module loading ---')
s = cut(s, '#include "vr_exports.h"', '/* The libraries bound by export offsets', '')
s = cut(s, 'static struct { char file[64]; int fw; uintptr_t base; } s_bound', 'static void *direct_alloc(',
        'int app_vr_helper_missing(void) { return 0; }\n\n')
s = cut(s, 'static const export_sig_t kPadVibration_1360[]', 'static double s_pulse_until[2];',
        'static void sense_vibration_bind(void)\n{\n    sceSenseVibrationMode = fan_scePadVrControllerSetVibrationMode;\n'
        '    sceSenseVibration = fan_scePadVrControllerSetVibration;\n}\n\n')
s = cut(s, '/* Validated 13.60 data layout', 'int app_vr_controller(int side', 'static void passthrough_bind(void) {}\n\n')
s = cut(s, 'uintptr_t app_vr_lib_base(const char *lib, int *fw)\n{', "/* Hand tracking's camera opens",
        'uintptr_t app_vr_lib_base(const char *lib, int *fw)\n{\n    (void)lib;\n    if (fw)\n        *fw = 0;\n    return 0;\n}\n\n')
s = cut(s, 'int app_vr_bind(', '/* The modules load through', 'int app_vr_bind(const char *lib, const char *const *names, void **slots, int n)\n'
        '{\n    (void)lib; (void)names; (void)slots; (void)n;\n    return -1;\n}\n\n')
s = cut(s, 'int app_vr_preload(void)\n{', 'static int setup(int user_id)',
        '#define BIND_FAKE(ret, name, args) name = fan_##name;\n'
        'int app_vr_preload(void)\n{\n    HMD2_FUNCS(BIND_FAKE)\n    VRTRACKER2_FUNCS(BIND_FAKE)\n    return 0;\n}\n\n')
s = cut(s, 'static int passthrough_pose_at(uint64_t time,ar_timed_pose *out)\n{', 'static void qmul(const float a[4], const float b[4], float o[4])\n{', '')
(F / 'src/app_vr.c').write_text(s, encoding='utf-8', newline='\n')

# o desenhista: so ganha a funcao que mostra os olhos na TV
r = (A / 'engine/media/src/eng_agc_runtime.c').read_text(encoding='utf-8')
r = sub(r, '#include "eng_audio_out.h"\n', 'extern volatile double eng_av_resync_s;   /* fantasma: sem o audio do PS5VR */\n')
r += '''
/* ---- fantasma: os dois olhos na TV ----------------------------------------
 * Acrescentado ao PS5VR (GPL-3.0-or-later). Desenha a imagem `buf` dos olhos
 * na TV, inteira e centralizada, e envia. So depois do eng_agc_runtime_present
 * do quadro VR. Na faixa preta de cima vai o numero do quadro em 12 casas de
 * 1/32 da largura (branca, preta, 8 bits do maior ao menor, paridade, branca):
 * quem recebe o video sabe de onde cada imagem foi desenhada. Baseado em eng_agc_composite_overlay. 0 = enviado. */
int eng_agc_vr_tv_espelho(int buf, unsigned codigo)
{
    if (!g_agc_dev.initialized || !s_vr.mem || buf < 0 || buf >= s_vr.count || g_agc_dev.frame_active)
        return -1;
    eng_agc_vr_set_view(NULL);
    eng_agc_runtime_frame_begin();
    if (!g_agc_dev.frame_active)
        return -2;
    eng_agc_runtime_clear_black();

    eng_agc_transient_ring_t *ring = &g_agc_dev.transient_ring;
    const uint32_t slot = g_agc_dev.current_slot;
    const eng_agc_user_data_layout_t ud = eng_agc_runtime_get_user_data_layout(ENG_AGC_PIPE_UI);
    eng_agc_transient_slice_t cons, cons_d, verts, vsh, tex_d, tex_b;
    int rc = 0;
    if (eng_agc_transient_ring_alloc(ring, slot, 80, 16, &cons) != ENG_AGC_TRANSIENT_OK ||
        eng_agc_transient_ring_alloc(ring, slot, 16, 16, &cons_d) != ENG_AGC_TRANSIENT_OK ||
        eng_agc_transient_ring_alloc(ring, slot, 13 * 4 * 20, 16, &verts) != ENG_AGC_TRANSIENT_OK ||
        eng_agc_transient_ring_alloc(ring, slot, 13 * 16, 16, &vsh) != ENG_AGC_TRANSIENT_OK ||
        eng_agc_transient_ring_alloc(ring, slot, 48, 16, &tex_b) != ENG_AGC_TRANSIENT_OK ||
        eng_agc_transient_ring_alloc(ring, slot, 48, 16, &tex_d) != ENG_AGC_TRANSIENT_OK)
        rc = -3;
    else if (!ud.vs_count || ud.vs_const_table_dword < 0 || ud.vs_vertex_table_dword < 0 ||
             ud.ps_texture_table_dword < 0 || ud.vs_count > 16 || ud.ps_count > 16)
        rc = -4;
    else if (s_vr.ten_bit || s_vr.fp16 ||
             eng_agc_build_tsharp_render_target((uint32_t *)tex_d.cpu, s_vr.buf_addr[buf],
                                                2u * s_vr.eye_w, s_vr.eye_h, 0) != 0 ||
             eng_agc_build_tsharp_rgba8((uint32_t *)tex_b.cpu, s_vr.white_addr, 16, 16, 256) != 0)
        rc = -5;
    if (rc == 0) {
        const float dw = (float)g_agc_dev.width, dh = (float)g_agc_dev.height;
        const float aspect = 2.0f * (float)s_vr.eye_w / (float)s_vr.eye_h;
        float w = dw, h = dw / aspect;
        if (h > dh) {
            h = dh;
            w = dh * aspect;
        }
        const float x0 = (dw - w) * 0.5f, y0 = (dh - h) * 0.5f;
        struct { float x, y; uint32_t rgba; float u, v; } *quad = (void *)verts.cpu;
        quad[0] = (typeof(*quad)){x0,     y0,     0xffffffffu, 0.0f, 0.0f};
        quad[1] = (typeof(*quad)){x0 + w, y0,     0xffffffffu, 1.0f, 0.0f};
        quad[2] = (typeof(*quad)){x0,     y0 + h, 0xffffffffu, 0.0f, 1.0f};
        quad[3] = (typeof(*quad)){x0 + w, y0 + h, 0xffffffffu, 1.0f, 1.0f};
        float *m = (float *)cons.cpu;
        memset(m, 0, 80);
        m[0] = 2.0f / dw;
        m[5] = -2.0f / dh;
        m[10] = 1.0f;
        m[12] = -1.0f;
        m[13] = 1.0f;
        m[15] = 1.0f;
        eng_agc_build_constant_vsharp((uint32_t *)cons_d.cpu, cons.gpu_addr, 80);
        eng_agc_build_vsharp((uint32_t *)vsh.cpu, verts.gpu_addr, 20, 4);
        eng_agc_build_ssharp((uint32_t *)tex_d.cpu + 8, 1, 1);

        g_agc_dev.bound_pipeline = -1;
        eng_agc_runtime_bind_pipeline(ENG_AGC_PIPE_UI);
        eng_agc_runtime_set_blend(ENG_AGC_BLEND_NONE);
        uint32_t vs_user[16] = {0}, ps_user[16] = {0};
        vs_user[ud.vs_const_table_dword] = (uint32_t)cons_d.gpu_addr;
        vs_user[ud.vs_vertex_table_dword] = (uint32_t)vsh.gpu_addr;
        ps_user[ud.ps_texture_table_dword] = (uint32_t)tex_d.gpu_addr;
        eng_agc_writer_set_user_data_gs(&g_agc_dev.current_cb, vs_user, ud.vs_count);
        eng_agc_writer_set_user_data_ps(&g_agc_dev.current_cb, ps_user, ud.ps_count);
        eng_agc_writer_draw_index(&g_agc_dev.current_cb, 6, g_agc_dev.quad_indices);
        eng_agc_runtime_note_draw();

        /* o codigo: um quadrado branco por casa acesa */
        eng_agc_build_ssharp((uint32_t *)tex_b.cpu + 8, 1, 0);
        ps_user[ud.ps_texture_table_dword] = (uint32_t)tex_b.gpu_addr;
        eng_agc_writer_set_user_data_ps(&g_agc_dev.current_cb, ps_user, ud.ps_count);
        const unsigned casas = 1u | (codigo & 1u) << 9 | (codigo >> 1 & 1u) << 8 | (codigo >> 2 & 1u) << 7 |
                               (codigo >> 3 & 1u) << 6 | (codigo >> 4 & 1u) << 5 | (codigo >> 5 & 1u) << 4 |
                               (codigo >> 6 & 1u) << 3 | (codigo >> 7 & 1u) << 2 |
                               (unsigned)__builtin_parity(codigo & 255u) << 10 | 1u << 11;
        const float lado = dw / 32.0f;
        for (int k = 0, n = 1; k < 12; k++) {
            if (!(casas >> k & 1u))
                continue;
            const float a = lado * (float)k, b = lado * (float)(k + 1), c = y0 < lado ? y0 : lado;
            quad = (void *)((uint8_t *)verts.cpu + n * 80);
            quad[0] = (typeof(*quad)){a, 0.0f, 0xffffffffu, 0.5f, 0.5f};
            quad[1] = (typeof(*quad)){b, 0.0f, 0xffffffffu, 0.5f, 0.5f};
            quad[2] = (typeof(*quad)){a, c,    0xffffffffu, 0.5f, 0.5f};
            quad[3] = (typeof(*quad)){b, c,    0xffffffffu, 0.5f, 0.5f};
            eng_agc_build_vsharp((uint32_t *)((uint8_t *)vsh.cpu + n * 16), verts.gpu_addr + n * 80, 20, 4);
            vs_user[ud.vs_vertex_table_dword] = (uint32_t)(vsh.gpu_addr + n * 16);
            eng_agc_writer_set_user_data_gs(&g_agc_dev.current_cb, vs_user, ud.vs_count);
            eng_agc_writer_draw_index(&g_agc_dev.current_cb, 6, g_agc_dev.quad_indices);
            eng_agc_runtime_note_draw();
            n++;
        }
    }
    eng_agc_runtime_present_tv();
    return rc;
}
'''
(F / 'engine/media/src/eng_agc_runtime.c').write_text(r, encoding='utf-8', newline='\n')
b = (A / 'engine/include/eng_boot_trace.h').read_text(encoding='utf-8')
b = sub(b, 'eng_bt_("PS5VR: " __VA_ARGS__)', 'eng_boot_log("" __VA_ARGS__)')
(F / 'engine/include/eng_boot_trace.h').write_text(b, encoding='utf-8', newline='\n')
