# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# Confere o que chegou ao Quest: cada ponto da imagem mostra a direcao que o app vai lhe dar?
import json, os, sys
import numpy as np
P, cena = sys.argv[1], sys.argv[2]
W, H, F, A = (3840, 2160, 108, 1.30) if cena == 'chip' else (2688, 1536, 77, 1.30)   # chip: a imagem crua que ele recebeu
d = json.load(open(P + '/quest.json')); qs = d['quadros']; T = W*H*3//2
nome = P + ('/v.nv12' if cena == 'chip' else '/v.yuv')
arq = open(nome, 'rb'); total = os.path.getsize(nome)//T
assert total >= (2 if cena == 'chip' else 5), f'poucos quadros: {total}'
porn = {}
for x in qs: porn.setdefault(x['n'] & 255, []).append(x)
lugar = ruido = 0; cods = []
for i in range(0, total, max(1, total//(4 if cena == 'chip' else 12))):
    arq.seek(i*T); b = np.frombuffer(arq.read(T), np.uint8).astype(float)
    Y = b[:W*H].reshape(H, W); U, V = (b[W*H:].reshape(H//2, W//2, 2)[..., i] for i in (0, 1)) if cena == 'chip' else (b[W*H:W*H*5//4].reshape(H//2, W//2), b[W*H*5//4:].reshape(H//2, W//2))
    casas = [Y[20:60, int((c + .5)*W/36) - 15:int((c + .5)*W/36) + 15].mean() for c in range(14)]
    bits = [int(c > 128) for c in casas]
    assert bits[0] == 1 and bits[1] == 0 and bits[11] == 1 and bits[12:] == [0, 0], ('faixa', bits)
    c = int(''.join(map(str, bits[2:10])), 2); assert bin(c).count('1') & 1 == bits[10], 'paridade'
    cods.append(c); assert c in porn, 'codigo sem anuncio'
    k = porn[c][0]; assert k['formato'] > 0; centro = (k['formato'] - 1)/100
    y = (Y - 16)*255/219; u = U.repeat(2, 0).repeat(2, 1) - 128; v = V.repeat(2, 0).repeat(2, 1) - 128
    R = y + 1.596*v; G = y - .392*u - .813*v; B = y + 2.017*u
    for e in (0, 1):
        o, dn, up, bx = k['tan']; la, lb = (o, dn) if e == 0 else (dn, o)
        w, h = W//2, H - F
        def eixo(n, a, b_):               # a volta que o app faz: do ponto da imagem para a tangente
            f = (np.arange(n) + .5)/n; cs = a/(a + b_); s = f - cs; lado = np.where(s < 0, cs, 1 - cs); p = abs(s)/lado
            r = p/((1 + centro) - centro*p); return np.where(s < 0, -r*a, r*b_)
        tx, ty = eixo(w, la, lb), eixo(h, up, bx)
        if cena != 'tela': fx, fy, az = (tx + A)/(2*A), (ty + A)/(2*A), 200 if e else 60
        else: fx, fy, az = (tx/la + 1)/2, (ty/up + 1)/2, 60
        mg = 24; s = np.s_[mg:h - mg, mg:w - mg]
        r, g, bl = (z[F:, e*w:(e + 1)*w][s] for z in (R, G, B))
        dentro = (abs(tx[None, mg:w-mg]) < A - .02) & (abs(ty[mg:h-mg, None]) < A - .02)
        pares = ((r, np.broadcast_to(30 + 195*fx[None, mg:w-mg], r.shape)), (g, np.broadcast_to(30 + 195*fy[mg:h-mg, None], r.shape)), (bl, np.full(r.shape, float(az))))
        ruido = max(ruido, *(np.percentile(abs(q - m)[dentro], 99) for q, m in pares))
        for q, m in pares[:2]:            # lugar: a reta entre o que veio e o que devia vir (1 e 0)
            inc, sol = np.polyfit(m[dentro], (q - m)[dentro], 1)
            lugar = max(lugar, *(abs(inc*z + sol) for z in (m[dentro].min(), m[dentro].max())))
        assert abs(np.median((bl - az)[dentro])) < 5, 'olho trocado'
print(f'{cena}: {total} imagens conferidas, codigos {cods[:4]}..., desvio de lugar no maximo {lugar*2*A/195*57.3:.2f} graus, ruido da compressao {ruido:.1f} de 255, tangentes {[round(x, 3) for x in qs[-1]["tan"]]}, centro {centro}')
assert lugar < 2.5 and ruido < 10, 'a imagem nao esta no lugar'
if cena != 'tela':
    g = np.array(list(d['giros'].values()))
    q = np.array([x['q'] for x in qs[2:]]); q /= np.linalg.norm(q, axis=1)[:, None]
    err = [np.degrees(2*np.arccos(min(1, abs(g @ x).max()))) for x in q]
    print(f'   giro anunciado com a imagem: fora da cabeca do Quest no maximo {max(err):.2f} graus')
    assert max(err) < 3, 'giro errado'
t = np.array([x[0] for x in d['envios']]); dt = np.diff(t)
print(f'   {(len(t) - 1)/(t[-1]-t[0]):.1f} imagens por segundo neste PC (nao e medida do console), maior buraco {dt.max()*1000:.0f} ms')
if cena == 'chip':
    w = [x[3] for x in d['envios']]; i = w.index(3840)
    assert i > 0 and set(w[:i]) == {2688} and set(w[i:]) == {3840}, 'a troca do programa para o chip'
    print(f'   chegou pelos dois: {i} pelo programa, {len(w) - i} pelo chip')
print('   CERTO')
