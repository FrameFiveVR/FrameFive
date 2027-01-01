#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# Quanto contraste de riscos finos chega ao olho, passando pelas contas de cada etapa (na largura):
# jogo (curvas do Horizon, do log) -> imagem do streaming (centro k) -> tela do app -> visor (~20 pontos por grau).
# Nao conta a compressao nem o realce. 100 = o risco chega inteiro.
import numpy as np
C = np.array([0, .0482, .1236, .2624, .5362, .7764, .8914, .9572, 1]); X = np.linspace(0, 1, 9)
d = np.diff(C) * 8; m = np.r_[d[0], 2 * d[:-1] * d[1:] / (d[:-1] + d[1:]), d[-1]]
def curva(x):
    i = np.minimum((x * 8).astype(int), 7); t = x * 8 - i
    return (2*t**3-3*t**2+1)*C[i] + (t**3-2*t**2+t)/8*m[i] + (3*t**2-2*t**3)*C[i+1] + (t**3-t**2)/8*m[i+1]
fino = np.linspace(0, 1, 400001); ida = curva(fino)
GA, GB, NG = 1.15, 1.235, 2000; QA, QB, NS = 1.111, 1.192, 1920
def le(v, u):                                   # bilinear, u em 0..1
    p = np.clip(u * len(v) - .5, 0, len(v) - 1.001); i = p.astype(int); f = p - i
    return v[i] * (1 - f) + v[i + 1] * f
def lugar(f, k):                                # espelho.ll/espelho.c: do fluxo para a tangente
    s = f * (QA + QB) - QA; l = np.where(s < 0, QA, QB); a = np.abs(s) / l
    return np.sign(s) * l * a / (1 + k - k * a)
def volta(t, k):                                # desenho.c
    l = np.where(t < 0, QA, QB); a = np.abs(t) / l
    return (QA + np.sign(t) * l * a * (1 + k) / (1 + k * a)) / (QA + QB)
def cadeia(sinal, k, na, passo=.25):
    u = (np.arange(NG * 8) + .5) / (NG * 8)     # o jogo desenha com 8 leituras por ponto
    t = np.interp(u, ida, fino) * (GA + GB) - GA
    jogo = sinal(t).reshape(NG, 8).mean(1)
    s = 0
    for o in ((.5 - passo, .5 + passo) if passo else (.5,)):
        s = s + le(jogo, curva((lugar((np.arange(NS) + o) / NS, k) + GA) / (GA + GB)))
    s = np.round(s / (2 if passo else 1) * 219) / 219
    app = le(s, volta((np.arange(na) + .5) / na * (QA + QB) - QA, k))
    v = np.tan(np.radians(np.arange(-40, 40, .05)))
    return v, le(app, (v + QA) / (QA + QB))
def contraste(cpg, a, b, *arg):                 # cpg = riscos por grau
    w = cpg * 360                               # fase em angulo
    r = []
    for f in (0, .25, .5, .75):
        v, y = cadeia(lambda t: .5 + .4 * np.sin(w * np.arctan(t) + 2 * np.pi * f), *arg)
        g = np.degrees(np.arctan(v)); q = (g >= a) & (g < b); h = w * np.arctan(v[q])
        r.append(2 * abs(np.mean((y[q] - y[q].mean()) * np.exp(-1j * h))) / .4)
    return 100 * np.mean(r)
if __name__ == '__main__':
    print('riscos por grau:                      ' + ''.join(f'{c:>12}' for c in ('4', '6', '8', '9.5')))
    for nome, a, b in (('centro 0-10 graus', 0, 10), ('meio 10-20', 10, 20), ('lado 25-35', 25, 35)):
        print(nome)
        for r, arg in (('hoje (centro 0,7; tela 2016)', (.7, 2016)), ('so a tela 2880', (.7, 2880)), ('centro 1,0; 2880', (1., 2880)),
                       ('centro 1,2; 2880', (1.2, 2880)), ('centro 1,5; 2880', (1.5, 2880)), ('1,2; 2880; PS5 1 leitura', (1.2, 2880, 0)),
                       ('1,2; 3168', (1.2, 3168))):
            print(f'  {r:36s}' + ''.join(f'{contraste(c, a, b, *arg):11.0f}%' for c in (4, 6, 8, 9.5)))
