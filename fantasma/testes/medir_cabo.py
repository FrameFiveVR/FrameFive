# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# Mede o caminho do cabo.c ate o Quest de verdade: la dentro, nc devolve tudo (portas 47450 e 47451).
import os,socket,sys,threading,time
t0=time.time()
while 1:
    try: s=socket.create_connection(('127.0.0.1',47450),1); break
    except OSError:
        if time.time()-t0>float(sys.argv[1]): sys.exit('ninguem autorizou')
        time.sleep(.5)
s.setsockopt(6,1,1); s.settimeout(10); v=socket.create_connection(('127.0.0.1',47451)); v.setsockopt(6,1,1); v.settimeout(10); time.sleep(.5)
def ida(c,n):
    d=os.urandom(n); t=time.perf_counter(); th=threading.Thread(target=c.sendall,args=(d,)); th.start(); b=bytearray()
    while len(b)<n:
        k=c.recv(1<<20)
        if not k: sys.exit('caiu')
        b+=k
    th.join(); assert bytes(b)==d,'veio diferente'; return (time.perf_counter()-t)*1000
def diz(n,l): l=sorted(l); print(f'{n}: meio {l[len(l)//2]:.2f} ms, 99% {l[int(len(l)*.99)]:.2f}, pior {l[-1]:.2f} ({len(l)})',flush=True)
diz('cabeca sozinha, 80 bytes, ida e volta',[ida(s,80) for _ in range(500)])
for n in (512,1024,16384,32768,65536,131072,262144): ida(v,n)
print('tamanhos redondos: ok')
fim=[0]; cab=[]
def cabeca():
    while not fim[0]: cab.append(ida(s,80)); time.sleep(.004)
th=threading.Thread(target=cabeca); th.start(); q=[]; t=time.time()
for i in range(60*8):
    q.append(ida(v,150000)); d=t+(i+1)/60-time.time()
    if d>0: time.sleep(d)
dur=time.time()-t; fim[0]=1; th.join()
diz('quadro de 150 KB (72 Mbps a 60), ida e volta',q); diz('cabeca junto com o video',cab); print(f'{len(q)/dur:.1f} quadros por segundo')
t=time.time(); ida(v,40_000_000); print(f'maximo, indo e voltando ao mesmo tempo: {40e6*8/1e6/(time.time()-t):.0f} Mbps em cada sentido')
