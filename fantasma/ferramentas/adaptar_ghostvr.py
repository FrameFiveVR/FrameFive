# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
"""Gera captura/ a partir do Ghost VR (referencias/, so leitura). A mudanca: o
servidor atende o PC pela rede, e so ele, em vez de um app no proprio PS5."""
from pathlib import Path
R = Path(__file__).resolve().parents[2]
A = R / 'referencias/Ghost-VR/remote'
D = R / 'fantasma/captura'
D.mkdir(exist_ok=True)
for a in ('capture/gv_capture_proto.h', 'capture/gv_capture_server.h', 'ps5/gv_avcap.c', 'ps5/gv_avcap.h', 'ps5/gv_avcap_api.h'):
    (D / Path(a).name).write_bytes((A / a).read_bytes())
s = (A / 'capture/gv_capture_server.c').read_text(encoding='utf-8')
def sub(a, b):
    global s
    assert s.count(a) == 1, (s.count(a), a)
    s = s.replace(a, b)
sub('#include "../ps5/gv_avcap_api.h"', '#include "gv_avcap_api.h"')
sub('int gv_capture_serve(const gv_capture_opts *o) {',
    '/* fantasma: o unico endereco atendido (ordem da rede); 0 = ninguem de fora */\nuint32_t fan_captura_pc;\n\n'
    'int gv_capture_serve(const gv_capture_opts *o) {')
sub('htonl(INADDR_LOOPBACK)', 'htonl(fan_captura_pc ? INADDR_ANY : INADDR_LOOPBACK)')
sub('    int fd = accept(ls, NULL, NULL);\n    if (fd < 0) continue;\n',
    '    struct sockaddr_in de;\n    socklen_t n_de = sizeof de;\n    int fd = accept(ls, (struct sockaddr *)&de, &n_de);\n    if (fd < 0) continue;\n'
    '    if (fan_captura_pc && de.sin_addr.s_addr != fan_captura_pc) {\n      logf_("recusado: nao e o PC anotado em pc.txt");\n      close(fd);\n      continue;\n    }\n')
# versao 0 = o PC pede para o programa sair, sem esperar os 10 minutos
sub('/* one title, from its hello until it leaves */', 'static int fan_sair;\n\n/* one title, from its hello until it leaves */')
sub('  if (read_full(fd, &h, sizeof h, 3000) ||', '  const int leu = read_full(fd, &h, sizeof h, 3000) == 0;\n  if (leu && h.magic == GV_CAP_MAGIC && h.version == 0) {\n    fan_sair = 1;\n    logf_("o PC pediu para sair");\n    return;\n  }\n  if (!leu ||')
sub('while (!(o->stop && *o->stop)) {\n    struct pollfd', 'while (!fan_sair && !(o->stop && *o->stop)) {\n    struct pollfd')
s = '/* DERIVADO do Ghost VR remote/capture/gv_capture_server.c (GPL-3.0-or-later), por\n * ferramentas/adaptar_ghostvr.py: atende so o PC, pela rede. */\n' + s
(D / 'gv_capture_server.c').write_text(s, encoding='utf-8', newline='\n')
