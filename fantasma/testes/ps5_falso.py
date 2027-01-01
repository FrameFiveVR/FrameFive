#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
"""Um PS5 de mentira para o app do Quest: mostra uma imagem de teste, para no meio e volta. Fotografa cada momento.
Vai pelo adb (forward), entao o app pensa que e o cabo. ps5_falso.py <adb> <aparelho> <pasta das fotos>"""
import os, socket, struct, subprocess, sys, threading, time
import numpy as np
from PIL import Image, ImageDraw, ImageFont
ADB, Q, D = sys.argv[1:4]
W, H, K = 2560, 1440, 36
adb = lambda *a, **k: subprocess.run([ADB, '-s', Q, *a], **k)
arq = os.path.join(D, 'falso.hevc')
if not os.path.exists(arq):
    base = Image.new('RGB', (W, H), (0, 0, 0)); d = ImageDraw.Draw(base); y0 = int(H * .05); fonte = ImageFont.truetype('arial.ttf', 60)
    for e in range(2):
        x0 = e * W // 2
        for i in range(9):
            for j in range(9):
                x, y = x0 + i * W // 18, y0 + j * (H - y0) // 9
                d.rectangle((x, y, x + W // 18 - 3, y + (H - y0) // 9 - 3), fill=((60 + 20 * i, 90, 60 + 18 * j) if (i + j) % 2 else (40, 50 + 12 * j, 90 + 14 * i)))
        d.text((x0 + W // 4 - 220, H // 2), 'TESTE ' + 'ED'[e], font=fonte, fill=(255, 255, 255))
    base = np.array(base)
    p = subprocess.Popen(['ffmpeg', '-y', '-v', 'error', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-s', f'{W}x{H}', '-r', '60', '-i', '-', '-vf', 'scale=out_color_matrix=bt709',
                          '-pix_fmt', 'yuv420p', '-c:v', 'libx265', '-preset', 'ultrafast', '-tune', 'zerolatency', '-b:v', '12M', '-x265-params',
                          'log-level=error:keyint=32:min-keyint=32:scenecut=0:repeat-headers=1:aud=1:bframes=0:slices=1', '-f', 'hevc', arq], stdin=subprocess.PIPE)
    for n in range(256):
        f = base.copy(); bits = [1, 0] + [n >> (7 - k) & 1 for k in range(8)] + [bin(n).count('1') & 1, 1]
        for k, b in enumerate(bits):
            if b: f[:y0, k * W // K:(k + 1) * W // K] = 255
        x = W // 8 + (n * 5) % (W // 4)
        for e in range(2): f[H // 3:H // 3 + 40, e * W // 2 + x:e * W // 2 + x + 40] = 255
        p.stdin.write(f.tobytes())
    p.stdin.close(); p.wait()
dados = open(arq, 'rb').read(); corte = []; i = 0
while (i := dados.find(b'\0\0\0\1\x46\1', i)) >= 0: corte.append(i); i += 4
quadros = [dados[a:b] for a, b in zip(corte, corte[1:] + [len(dados)])]
print(len(quadros), 'quadros', flush=True)
primeiro = quadros[0]; cab = primeiro[:primeiro.find(b'\0\0\1\x26')] if b'\0\0\1\x26' in primeiro else primeiro[:200]
for p in (47360, 47361, 47362): adb('forward', f'tcp:{p + 100}', f'tcp:{p}', stdout=subprocess.DEVNULL)
fim = threading.Event(); mudo = threading.Event(); pose = [0, 1.6, 0, 0, 0, 0, 1]; seq = 0
c = socket.create_connection(('127.0.0.1', 47460)); c.setsockopt(6, 1, 1)
def controle():
    global pose, seq
    b = b''
    c.sendall(b'FANH' + bytes(12))
    while not fim.is_set():
        try: r = c.recv(8192)
        except OSError: return
        if not r: return
        b += r
        while len(b) >= 80:
            m, b = b[:80], b[80:]
            if m[:4] == b'FAN1':
                seq = struct.unpack_from('<I', m, 4)[0]; pose = list(struct.unpack_from('<7f', m, 24))
                if not mudo.is_set(): c.sendall(b'FANR' + m[4:12] + bytes(4))
threading.Thread(target=controle, daemon=True).start()
bib = [None]
def biblioteca(aberto):
    bib[0] = socket.create_connection(('127.0.0.1', 47462)); bib[0].sendall(b'NXST' + struct.pack('<I', 24) + aberto.encode().ljust(16, b'\0') + bytes(8))
video = [None]; mandar = threading.Event(); mandar.set()
def tocar():
    n = 0; prox = time.perf_counter()
    v = video[0] = socket.create_connection(('127.0.0.1', 47461)); v.setsockopt(6, 1, 1)
    pac = lambda tipo, chave, m: struct.pack('<IBBHIHHQ', 0x31435647, tipo, chave, W, len(m), H, 0, time.perf_counter_ns()).ljust(40, b'\0') + m
    v.sendall(pac(1, 0, cab))
    while not fim.is_set():
        if not mandar.is_set():
            time.sleep(.01); prox = time.perf_counter()
            if n % 32: n = (n // 32 + 1) * 32
            continue
        k = n % 256
        c.sendall(b'FANQ' + struct.pack('<IIBBBB', k, seq, 0, 0, 1, 0) + struct.pack('<11f', *pose, 1.235, 1.327, 1.327, 1.428).ljust(48, b'\0'))
        v.sendall(pac(3, int(k % 32 == 0), quadros[k])); n += 1; prox += 1 / 60
        if (d := prox - time.perf_counter()) > 0: time.sleep(d)
def foto(nome):
    r = adb('exec-out', 'screencap', '-p', stdout=subprocess.PIPE).stdout; open(os.path.join(D, nome + '.png'), 'wb').write(r); print('foto', nome, flush=True)
if len(sys.argv) > 4:   # so manda o video por tantos segundos, para medir
    threading.Thread(target=tocar, daemon=True).start(); time.sleep(float(sys.argv[4])); os._exit(0)
# o PS5 de verdade tambem fala com o app e diria "nenhum jogo aberto": o de mentira repete o seu estado sem parar
def insistir():
    m = b'NXST' + struct.pack('<I', 24) + b'PPSA05666'.ljust(16, b'\0') + bytes(8)
    while not fim.is_set():
        try:
            if bib[0] is None: biblioteca('PPSA05666')
            else: bib[0].sendall(m)
        except OSError: bib[0] = None
        time.sleep(.03)
threading.Thread(target=insistir, daemon=True).start(); threading.Thread(target=tocar, daemon=True).start()
time.sleep(14.5)     # as dicas do comeco tem prioridade sobre o sinalzinho
mandar.clear(); mudo.set(); time.sleep(.45); mandar.set(); mudo.clear(); time.sleep(.25); foto('v2_sinal')
time.sleep(1.5); mandar.clear(); mudo.set(); time.sleep(2.2); foto('v3_queda'); foto('v3_queda2')
mandar.set(); mudo.clear(); time.sleep(2); foto('v4_voltou')
fim.set(); time.sleep(.2)
for p in (47360, 47361, 47362): adb('forward', '--remove', f'tcp:{p + 100}')
