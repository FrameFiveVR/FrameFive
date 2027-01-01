# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
"""Manda build/NexoVR-VR1.elf (jogos de PS VR1) ao carregador do PS5 e mostra o registro dele.
python ligar_vr1.py <IP do PS5> [log]      log = so ler, nada e enviado"""
import ftplib, io, socket, sys, time
from pathlib import Path
ip, so_log = sys.argv[1], sys.argv[2:] == ['log']
if not so_log:
    b = (Path(__file__).parents[1] / 'build/NexoVR-VR1.elf').read_bytes()
    assert b[:4] == b'\x7fELF'
    with socket.create_connection((ip, 9021), 10) as s:
        s.sendall(b); s.shutdown(socket.SHUT_WR)
    time.sleep(3)
f, o = ftplib.FTP(), io.BytesIO()
f.connect(ip, 2121, timeout=15); f.login()
try:
    f.retrbinary('RETR /data/nexovr/vr1/agent.log', o.write)
except ftplib.error_perm as e:
    print('ainda nao ha registro:', e)
print(o.getvalue().decode('utf-8', 'replace')[-20000:])
