# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# No Windows: empresta a porta USB do Quest (interface do adb) ao cabo.c rodando no WSL. So passa bytes.
# O adb do PC precisa estar parado. uso: python rele_usb.py PORTA ENDERECO
import builtins
import ctypes as C,socket,struct,sys,threading,time
from ctypes import wintypes as W
def print(*a,**k): builtins.print(f'[{time.time()%1000:.3f}]',*a,**k)
class GUID(C.Structure): _fields_=[('a',W.DWORD),('b',W.WORD),('c',W.WORD),('d',C.c_ubyte*8)]
class DID(C.Structure): _fields_=[('n',W.DWORD),('g',GUID),('f',W.DWORD),('r',C.c_void_p)]
class PIPE(C.Structure): _fields_=[('t',C.c_int),('id',C.c_ubyte),('mps',W.USHORT),('iv',C.c_ubyte)]
G=GUID(0xF72FE0D4,0xCBCB,0x407D,(C.c_ubyte*8)(0x88,0x14,0x9E,0xD6,0x73,0xD0,0xDD,0x6B))
S=C.WinDLL('setupapi',use_last_error=True); K=C.WinDLL('kernel32',use_last_error=True); U=C.WinDLL('winusb',use_last_error=True)
S.SetupDiGetClassDevsW.restype=C.c_void_p; K.CreateFileW.restype=C.c_void_p; K.CreateEventW.restype=C.c_void_p
h=S.SetupDiGetClassDevsW(C.byref(G),None,None,0x12); caminho=None
for i in range(20):
    d=DID(); d.n=C.sizeof(d)
    if not S.SetupDiEnumDeviceInterfaces(C.c_void_p(h),None,C.byref(G),i,C.byref(d)): break
    b=C.create_string_buffer(1024); C.memmove(b,struct.pack('<I',8),4)
    if S.SetupDiGetDeviceInterfaceDetailW(C.c_void_p(h),C.byref(d),b,1024,None,None):
        p=C.wstring_at(C.addressof(b)+4)
        if 'vid_2833' in p.lower(): caminho=p
if not caminho: sys.exit('Quest nao achado no USB')
f=K.CreateFileW(caminho,0xC0000000,3,None,3,0x40000080,None)
if f==C.c_void_p(-1).value: sys.exit(f'nao abriu o Quest ({C.get_last_error()}): o adb ainda esta ligado?')
u=C.c_void_p()
if not U.WinUsb_Initialize(C.c_void_p(f),C.byref(u)): sys.exit(f'WinUsb_Initialize {C.get_last_error()}')
ent=sai=0
for i in range(2):
    q=PIPE(); U.WinUsb_QueryPipe(u,0,i,C.byref(q))
    if q.id&0x80: ent=q.id
    else: sai=q.id
    print(f'canal {q.id:02x} pacote {q.mps}',flush=True)
um=C.c_ubyte(1); U.WinUsb_SetPipePolicy(u,sai,1,1,C.byref(um))     # pacote vazio no fim, como FORCE_SHORT
class OV(C.Structure): _fields_=[('i',C.c_void_p),('j',C.c_void_p),('o',C.c_ulonglong),('e',C.c_void_p)]
def passa(fn,canal,b,n):
    o=OV(); o.e=K.CreateEventW(None,True,False,None); k=W.DWORD()
    if not fn(u,canal,b,n,None,C.byref(o)) and C.get_last_error()!=997: e=C.get_last_error(); K.CloseHandle(C.c_void_p(o.e)); return -e
    r=U.WinUsb_GetOverlappedResult(u,C.byref(o),C.byref(k),True); e=C.get_last_error(); K.CloseHandle(C.c_void_p(o.e)); return k.value if r else -e
for _ in range(100):
    try: s=socket.create_connection((sys.argv[2],int(sys.argv[1])),1); break
    except OSError: time.sleep(.1)
print('ligado ao console',flush=True); s.settimeout(None); s.setsockopt(6,1,1); tr=threading.Lock(); pede=threading.Semaphore(0); quer=[]
def tudo(n):
    b=bytearray(n); v=memoryview(b); k=0
    while k<n:
        r=s.recv_into(v[k:]); 
        if not r: raise EOFError
        k+=r
    return b
def leitor():
    b=C.create_string_buffer(1<<18)
    while 1:
        pede.acquire(); n=quer.pop(0); k=passa(U.WinUsb_ReadPipe,ent,b,n)
        if k<0: print('leitura',-k,flush=True); s.close(); return
        with tr: s.sendall(struct.pack('<II',ord('r'),k)+C.string_at(b,k))
threading.Thread(target=leitor,daemon=True).start()
try:
    while 1:
        t,n=struct.unpack('<II',tudo(8))
        if t==ord('R'): quer.append(n); pede.release()
        else:
            d=tudo(n); k=passa(U.WinUsb_WritePipe,sai,(C.c_char*n).from_buffer(d),n)
            if k<0: print('escrita',-k,flush=True); break
            with tr: s.sendall(struct.pack('<II',ord('w'),k))
except (EOFError,OSError) as e: print('fim do console:',repr(e),flush=True)
U.WinUsb_AbortPipe(u,ent); U.WinUsb_Free(u); K.CloseHandle(C.c_void_p(f)); print('rele: fim')
