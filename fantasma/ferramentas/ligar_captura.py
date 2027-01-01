# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
"""Manda build/nexovr-capture.elf ao carregador do PS5 (porta 9021). Ele sai
sozinho apos 4 horas sem uso. python ligar_captura.py <IP do PS5> [sair]
Com "sair", desliga o que estiver rodando."""
import socket, struct, sys, time
from pathlib import Path
ip = sys.argv[1]
def aberta(p):
    try: socket.create_connection((ip, p), 2).close(); return True
    except OSError: return False
if sys.argv[2:] == ['sair']:
    with socket.create_connection((ip, 9768), 3) as s: s.sendall(struct.pack('<8I', 0x31435647, 0, 0, 0, 0, 0, 0, 0)); s.recv(1)
    sys.exit('desligada')
if aberta(9768): sys.exit('a gravacao ja esta ligada')
b = (Path(__file__).parents[1] / 'build/nexovr-capture.elf').read_bytes()
with socket.create_connection((ip, 9021), 10) as s:
    s.sendall(b); s.shutdown(socket.SHUT_WR)
for _ in range(10):
    time.sleep(1)
    if aberta(9768): print('gravacao ligada'); break
else: sys.exit('mandei, mas a porta 9768 nao abriu')
