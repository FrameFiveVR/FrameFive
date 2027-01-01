# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
"""Copia uma pasta de app de um .zip para /data/homebrew do PS5, so se ela ainda
nao existir la. Monta em /data/fantasma/ e so muda de lugar depois de conferida.
python copiar_pasta.py <IP do PS5> <arquivo.zip> <PASTA>"""
import ftplib, hashlib, sys, zipfile
ip, arq, pasta = sys.argv[1:4]
z = zipfile.ZipFile(arq)
f = ftplib.FTP(); f.connect(ip, 2121, timeout=60); f.login()
def lista(d):
    L = []; f.retrlines('LIST ' + d, L.append)
    return {l.split(None, 8)[8]: int(l.split(None, 8)[4]) for l in L}
if pasta in lista('/data/homebrew'):
    sys.exit('ja existe no PS5: nada foi feito')
T = '/data/fantasma/' + pasta + '.novo'
def cria(d):
    try: f.mkd(d)
    except ftplib.error_perm: pass
cria(T)
feitas, erros = {pasta}, 0
for i in z.infolist():
    if i.is_dir():
        continue
    assert i.filename.startswith(pasta + '/') and '..' not in i.filename
    partes = i.filename.split('/')
    for k in range(2, len(partes)):
        d = '/'.join(partes[:k])
        if d not in feitas:
            feitas.add(d); cria(T + d[len(pasta):])
    destino = T + i.filename[len(pasta):]
    with z.open(i) as a:
        f.storbinary('STOR ' + destino, a, 1 << 20)
    h = hashlib.sha256(); f.retrbinary('RETR ' + destino, h.update, 1 << 20)
    if h.digest() != hashlib.sha256(z.read(i)).digest():
        erros += 1; print('DIFERENTE:', i.filename)
if erros:
    sys.exit('copia com erro: ficou em ' + T + ', fora da lista de apps')
f.rename(T, '/data/homebrew/' + pasta)
print('copiado e conferido:', sorted(lista('/data/homebrew/' + pasta)))
f.quit()
