# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
"""Troca o eboot.bin do Headset Fantasma no PS5, so com o app fechado.
Espera ate 10 minutos o app fechar.
python trocar.py <IP do PS5> <IP do PC>"""
import ftplib, io, sys, time
from pathlib import Path
ip = sys.argv[1]; novo = (Path(__file__).parents[1] / 'build/app/PPSA97360/eboot.bin').read_bytes()
f = ftplib.FTP(); f.connect(ip, 2121, timeout=30); f.login()
def get(p):
    b = io.BytesIO(); f.retrbinary('RETR ' + p, b.write); return b.getvalue()
for i in range(45):
    a = get('/data/fantasma/log.txt'); time.sleep(12); b = get('/data/fantasma/log.txt')
    if a == b:
        break
    if i == 0:
        print('o app esta aberto; esperando fechar', flush=True)
else:
    sys.exit('O APP CONTINUA ABERTO: nada foi trocado')
print('ultima linha:', b.decode('utf-8', 'replace').splitlines()[-1])
f.storbinary('STOR /data/fantasma/pc.txt', io.BytesIO(sys.argv[2].encode() + b'\n'))
print('pc.txt:', get('/data/fantasma/pc.txt'))
D = '/data/homebrew/PPSA97360/'
f.storbinary('STOR ' + D + 'eboot.novo', io.BytesIO(novo))
if get(D + 'eboot.novo') != novo:
    f.delete(D + 'eboot.novo'); sys.exit('a copia chegou diferente: nada foi trocado')
f.delete(D + 'eboot.bin'); f.rename(D + 'eboot.novo', D + 'eboot.bin')
print('trocado e igual:', get(D + 'eboot.bin') == novo, len(novo))
L = []; f.retrlines('LIST /data/homebrew', L.append); print([l for l in L if '.part' in l]); f.quit()
