# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
"""Manda build/NexoVR-PS5.elf ao carregador do PS5 (porta 9021) e mostra
o registro dele. python ligar_residente.py <IP do PS5> [log | sair]"""
import ftplib, io, socket, sys, time
from pathlib import Path
ip, que = sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else ''
def ftp():
    f = ftplib.FTP(); f.connect(ip, 2121, timeout=15); f.login(); return f
def log():
    f, b = ftp(), io.BytesIO()
    f.retrbinary('RETR /data/nexovr/residente.log', b.write); f.quit()
    return b.getvalue().decode('utf-8', 'replace')
if que == 'sair':
    f = ftp(); f.storbinary('STOR /data/nexovr/residente.sair', io.BytesIO(b'')); f.quit()
    time.sleep(2)
elif que != 'log':
    b = (Path(__file__).parents[1] / 'build/NexoVR-PS5.elf').read_bytes()
    with socket.create_connection((ip, 9021), 10) as s:
        s.sendall(b); s.shutdown(socket.SHUT_WR)
    time.sleep(3)
print(log())
