# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# Um Quest de mentira na outra ponta do cabo: fala adb com cabo.c, confere a assinatura e devolve o que recebe.
# Segue o combinado a risca: um pedaco por vez, cabecalho e corpo em transferencias separadas.
import base64,hashlib,os,queue,socket,struct,sys,threading,time
porta=int(sys.argv[1]); MAX=1<<20
usb=socket.socket(); usb.setsockopt(6,1,1)
for _ in range(100):
    try: usb.connect(('127.0.0.1',porta)); break
    except OSError: time.sleep(.05)
ent=queue.Queue(); para=queue.Queue(); erros=[]; pub=None; reverso=[]
def tudo(n):
    b=b''
    while len(b)<n:
        k=usb.recv(n-len(b))
        if not k: raise EOFError
        b+=k
    return b
tr=threading.Lock()
def rele():
    try:
        while 1:
            t,n=struct.unpack('<II',tudo(8))
            if t==ord('W'):
                para.put(tudo(n))
                with tr: usb.sendall(struct.pack('<II',ord('w'),n))
            else: threading.Thread(target=entrega,args=(n,),daemon=True).start()
    except EOFError: para.put(None)
def entrega(n):
    b=ent.get()
    if len(b)>n: erros.append(f'pediu {n}, mandei {len(b)}'); b=b[:n]
    with tr: usb.sendall(struct.pack('<II',ord('r'),len(b))+b)
threading.Thread(target=rele,daemon=True).start()
def manda(c,a,b,d=b''):
    c=int.from_bytes(c,'little'); ent.put(struct.pack('<6I',c,a,b,len(d),sum(d)&0xffffffff,c^0xffffffff))
    if d: ent.put(d)
def recebe(limite=10):
    h=para.get(timeout=limite)
    if h is None: return None
    assert len(h)==24,len(h)
    c,a,b,n,s,m=struct.unpack('<6I',h); assert c^0xffffffff==m
    d=para.get(timeout=5) if n else b''; assert len(d)==n
    return c.to_bytes(4,'little'),a,b,d,s
# lixo de uma conversa anterior, antes de tudo
ent.put(b'\x55'*300); ent.put(b'\x55'*24)
c,a,b,d,s=recebe(); assert c==b'CNXN' and s==sum(d),(c,s); 
t1=os.urandom(20); manda(b'AUTH',1,0,t1)
c,a,b,sig,s=recebe(); assert c==b'AUTH' and a==2 and len(sig)==256
t2=os.urandom(20); manda(b'AUTH',1,0,t2)            # nao conheco: quero a chave publica
c,a,b,d,s=recebe(); assert c==b'AUTH' and a==3 and d[-1]==0
k=base64.b64decode(d.split(b' ')[0]); n=int.from_bytes(k[8:264],'little')
assert pow(int.from_bytes(sig,'big'),65537,n).to_bytes(256,'big')[-20:]==t1; print('certo: pede a autorizacao, com a assinatura certa')
time.sleep(.3); manda(b'CNXN',0x01000001,MAX,b'device::x\0')
fios={}; prox=[100]
def ligado():                                       # liga como o jogo faz, em 127.0.0.1
    pass
def servidor():
    while 1:
        r=recebe(60)
        if r is None: return
        c,a,b,d,s=r
        if c==b'OPEN':
            prox[0]+=1; e=prox[0]; nome=d[:-1].decode()
            if nome.startswith('reverse:'):
                reverso.append(nome); manda(b'OKAY',e,a); fios[e]=dict(r=a,ok=1,t='rev'); manda(b'WRTE',e,a,b'OKAY'); continue
            if nome=='tcp:47362': manda(b'CLSE',0,a); continue      # app fechado
            fios[e]=dict(r=a,ok=1,t=nome,fila=[],tot=0); manda(b'OKAY',e,a)
        elif c==b'WRTE':
            f=fios.get(b)
            if not f: manda(b'CLSE',0,a); continue
            if f['t']=='exec:instala':
                manda(b'OKAY',b,a); f['tot']+=len(d)
                if f['tot']==700000: manda(b'WRTE',b,a,b'Success')
                continue
            if f['t']=='cap': f['got']+=d; manda(b'OKAY',b,a); continue
            manda(b'OKAY',b,a); f['fila']+= [d]
            if f['ok']: f['ok']=0; manda(b'WRTE',b,a,f['fila'].pop(0))
        elif c==b'OKAY':
            f=fios.get(b)
            if a and f and f['t']=='cap' and f['r']==0: f['r']=a; f['ok']=1; continue
            if f and f['t']=='rev': manda(b'CLSE',b,a); fios.pop(b); continue
            if f and f.get('fila'): manda(b'WRTE',b,a,f['fila'].pop(0))
            elif f: f['ok']=1
        elif c==b'CLSE':
            if b in fios: fios[b]['fim']=1
sv=threading.Thread(target=servidor,daemon=True); sv.start(); time.sleep(.5)
assert reverso==['reverse:forward:tcp:9768;tcp:9768']; print('certo: pede o caminho do som')
def eco(p,tam,vezes,res):
    s=socket.create_connection(('127.0.0.1',p)); s.setsockopt(6,1,1); s.settimeout(20); pior=0
    for i in range(vezes):
        d=os.urandom(tam); t=time.time(); th=threading.Thread(target=s.sendall,args=(d,)); th.start(); b=b''
        while len(b)<tam:
            k=s.recv(1<<20)
            if not k: erros.append(f'{p}: caiu'); return
            b+=k
        th.join(); pior=max(pior,time.time()-t)
        if b!=d: erros.append(f'{p}: veio diferente'); return
    res.append((p,tam,vezes,round(pior*1000,1))); s.close()
res=[]; th=[threading.Thread(target=eco,args=a+(res,)) for a in ((47361,300000,40),(47360,80,300),(47360,512,60),(47361,131072,20),(47360,1024,60))]
[t.start() for t in th]; [t.join(40) for t in th]
assert not erros and len(res)==5,(erros,res); print('certo: cinco ligacoes juntas, tudo volta igual;',res)
s=socket.create_connection(('127.0.0.1',47362)); s.settimeout(5); assert s.recv(10)==b''; print('certo: app fechado, a ligacao cai na hora')
# muitas ligacoes, uma atras da outra
r2=[]
for i in range(60): eco(47360,700,1,r2)
assert len(r2)==60 and not erros; print('certo: 60 ligacoes seguidas')
# o Quest pede o som (porta 9768 do console)
cap=socket.socket(); cap.setsockopt(1,2,1); cap.bind(('127.0.0.1',9768)); cap.listen(2)
prox[0]+=1; e=prox[0]; fios[e]=dict(r=0,ok=0,t='cap',got=b''); manda(b'OPEN',e,0,b'tcp:9768\0'); x,_=cap.accept()
som=os.urandom(3000000); x.sendall(som)
for _ in range(200):
    if len(fios[e]['got'])==len(som): break
    time.sleep(.02)
assert fios[e]['got']==som; manda(b'WRTE',e,fios[e]['r'],b'S'*32); x.settimeout(5); assert x.recv(100)==b'S'*32; print('certo: o som passa')
prox[0]+=1; manda(b'OPEN',prox[0],0,b'tcp:22\0'); time.sleep(.3)
# o jogo parado de ler: o resto continua
p=socket.create_connection(('127.0.0.1',47361)); 
def enche():
    try: p.sendall(os.urandom(6000000))
    except OSError: pass
threading.Thread(target=enche,daemon=True).start(); time.sleep(.5); r3=[]; eco(47360,80,200,r3); assert r3 and not erros; print('certo: um lado parado nao trava a cabeca;',r3)
usb.close(); time.sleep(.5)
try: socket.create_connection(('127.0.0.1',47360),1); sys.exit('ERRO: a porta ficou aberta')
except OSError: print('certo: cabo tirado, as portas fecham (o jogo volta ao Wi-Fi)')
print('OK')
