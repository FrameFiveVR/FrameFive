# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# So a ida, como o video: manda N bytes, o Quest le os N e responde uma letra.
import os,socket,time
for _ in range(30):
    try: s=socket.create_connection(('127.0.0.1',47452),1); break
    except OSError: time.sleep(.5)
s.setsockopt(6,1,1); s.settimeout(10)
def ida(n):
    d=b'%d\n'%n; s.sendall(d); time.sleep(.004); d=os.urandom(n); t=time.perf_counter(); s.sendall(d)
    assert s.recv(16)==b'k\n'; return (time.perf_counter()-t)*1000
for n in (80,40000,80000,150000,150000,300000,1000000):
    l=sorted(ida(n) for _ in range(100)); print(f'{n} bytes: meio {l[50]:.2f} ms, 95% {l[95]:.2f}, pior {l[-1]:.2f}',flush=True)
