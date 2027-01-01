# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
"""Gera build/falso.h264: 256 quadros como a TV do PS5 os mostra (dois olhos e o
codigo), com a cabeca virando. Uma faixa vertical fica parada no mundo, a 0 graus:
vermelha no olho esquerdo, azul no direito; e uma horizontal verde na altura 0."""
import math, subprocess, sys, shutil
import numpy as np
W, H = 1280, 720
ew, eh, y0 = W // 2, W // 2, (H - W // 2) // 2
tans = [(1.84 * 1.15, .95 * 1.15), (.95 * 1.15, 1.84 * 1.15)]
up = 1.33 * 1.15
enc = sys.argv[1] if len(sys.argv) > 1 else 'libx264'
op = ['-preset', 'ultrafast', '-tune', 'zerolatency'] if enc == 'libx264' else []
p = subprocess.Popen([shutil.which('ffmpeg'), '-y', '-v', 'error', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-s', f'{W}x{H}', '-r', '60', '-i', '-',
    '-vf', 'scale=out_color_matrix=bt709', '-colorspace', 'bt709', '-color_primaries', 'bt709', '-color_trc', 'bt709', '-pix_fmt', 'yuv420p',
    '-c:v', enc, *op, '-b:v', '20M', '-g', '64', '-bf', '0', '-x264-params', 'aud=1:repeat-headers=1', '-f', 'h264', 'build/falso.h264'], stdin=subprocess.PIPE)
for n in range(256):
    yaw = math.radians(20) * math.sin(2 * math.pi * n / 256)     # + = para a esquerda
    f = np.zeros((H, W, 3), np.uint8)
    for e, (l, r) in enumerate(tans):
        x = -l + (np.arange(ew) + .5) / ew * (l + r)
        y = up - (np.arange(eh) + .5) / eh * 2 * up
        olho = np.full((eh, ew, 3), 60, np.uint8)
        ang = yaw - np.arctan(x)                                  # giro do mundo em cada coluna
        olho[:, np.abs(ang) < .05] = (255, 0, 0) if e == 0 else (0, 0, 255)
        olho[np.abs(y) < .03, :] = (0, 200, 0)
        f[y0:y0 + eh, e * ew:(e + 1) * ew] = olho
    bits = [1, 0] + [n >> (7 - k) & 1 for k in range(8)] + [bin(n).count('1') & 1, 1]
    for k, b in enumerate(bits):
        if b: f[:W // 32, k * W // 32:(k + 1) * W // 32] = 255
    p.stdin.write(f.tobytes())
p.stdin.close()
sys.exit(p.wait())
