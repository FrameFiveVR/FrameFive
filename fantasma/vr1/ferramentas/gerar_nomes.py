#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
# Faz nids_gen.h, hooks.inc e defaults.inc do agente do Ghost VR (o gerador deles nao vem no codigo publico).
# Uso: gerar_nomes.py <pasta do agente> <pasta de saida> [mais.def ...]
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'modulo'))
from gerar_nids import nid

def linhas(p):
    for l in Path(p).read_text(encoding='utf-8').splitlines():
        l = l.split('#')[0].strip()
        if l:
            yield l

def par(n):
    n, _, k = n.partition('=')
    return n, nid(k[1:]) if k[:1] == '@' else k or nid(n)   # x=@nome: x e so como o codigo a chama

def main(a, o, mais):
    a, o = Path(a), Path(o)
    o.mkdir(parents=True, exist_ok=True)
    imp = {}
    for f in [a / 'imports.def', *mais]:
        for l in linhas(f):
            mod, n = l.split()
            n, k = par(n)
            imp[n] = (mod, k)
    hk = dict(par(l) for l in linhas(a / 'hooks.def'))
    s = ['/* gerado por vr1/ferramentas/gerar_nomes.py */', '#pragma once']
    for n, (m, k) in imp.items():
        s += [f'#define NID_{n} "{k}"', f'#define MOD_{n} "{m}"']
    s += [f'#define HNID_{n} "{k}"' for n, k in hk.items()]
    s += [f'#define NID_{n} "{k}"' for n, k in hk.items() if n not in imp]
    (o / 'nids_gen.h').write_text('\n'.join(s) + '\n', newline='\n')
    (o / 'hooks.inc').write_text(''.join(f'H({n})\n' for n in hk), newline='\n')
    feitos, d = set(hk.values()), []
    for l in linhas(a / 'vrlibs.tsv'):
        m, _, k, n = (l.split('\t') + [''])[:4]
        n = n or 'sem nome ' + k
        assert len(k) == 11, l
        if k not in feitos:
            feitos.add(k)
            d.append(f'D({len(d)}, "{k}", "{n}", "{m}")\n')
    (o / 'defaults.inc').write_text(''.join(d), newline='\n')
    print(f'{len(imp)} importadas, {len(hk)} trocadas, {len(d)} com resposta padrao')

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2], sys.argv[3:])
