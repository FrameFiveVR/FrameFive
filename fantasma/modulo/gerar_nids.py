#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
# O nome curto (NID) de cada funcao que o modulo troca: base64 dos 8 primeiros
# bytes de sha1(nome + sufixo), ao contrario. Conta do PS5VR (app_vr.c, nid_of).
import base64, hashlib, re
from pathlib import Path

A = Path(__file__).resolve().parent
SUF = bytes.fromhex('518D64A635DED8C1E6B039B1C3E55230')

def nid(n):
    return base64.b64encode(hashlib.sha1(n.encode() + SUF).digest()[:8][::-1], b'+-').decode()[:11]

if __name__ == '__main__':
    fonte = (A / 'modulo.c').read_text(encoding='utf-8')
    nomes = sorted(set(re.findall(r'\b(?:H|HV|F)\((sce\w+)\)', fonte)))
    assert nid('sceKernelUsleep') == '1jfXLRVzisc' and nid('scePadReadState') == 'YndgXqQVV7c'
    o = A.parent / 'build/modulo/nids.h'
    o.parent.mkdir(parents=True, exist_ok=True)
    o.write_text('/* gerado por modulo/gerar_nids.py */\n' +
                 ''.join(f'#define NID_{n} "{nid(n)}"\n' for n in nomes), newline='\n')
    print(len(nomes), 'nomes')
