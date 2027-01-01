# SPDX-License-Identifier: GPL-3.0-or-later
# a pretend PS5: library, control, video (HEVC then H.264), sound, loader port
import socket,struct,threading,time,subprocess,os,io,sys
import numpy as np
from PIL import Image,ImageDraw,ImageFont
IP=socket.gethostbyname(socket.gethostname())
W,H,K=2560,1440,36
def video(cod):
    arq='falso.'+cod
    if not os.path.exists(arq):
        b=Image.new('RGB',(W,H));d=ImageDraw.Draw(b);y0=int(H*.05);f=ImageFont.truetype('/usr/share/fonts/truetype/roboto/unhinted/RobotoTTF/Roboto-Medium.ttf',90)
        for e in range(2):
            x0=e*W//2
            for i,c in enumerate([(255,0,0),(0,255,0),(0,0,255),(255,255,0),(255,255,255),(128,128,128),(0,255,255),(255,0,255)]):
                d.rectangle((x0+i*W//16,y0,x0+(i+1)*W//16-1,H),fill=c)
            d.text((x0+W//4-150,H//2),cod+' '+'LR'[e],font=f,fill=(0,0,0))
        b=np.array(b)
        p=subprocess.Popen(['ffmpeg','-y','-v','error','-f','rawvideo','-pix_fmt','rgb24','-s',f'{W}x{H}','-r','60','-i','-','-vf','scale=out_color_matrix=bt709','-pix_fmt','yuv420p','-c:v','libx265' if cod=='hevc' else 'libx264','-preset','ultrafast','-tune','zerolatency','-b:v','12M']+(['-x265-params','log-level=error:keyint=32:min-keyint=32:scenecut=0:repeat-headers=1:aud=1:bframes=0:slices=1'] if cod=='hevc' else ['-g','32','-x264-params','aud=1:repeat-headers=1'])+['-f',cod,arq],stdin=subprocess.PIPE)
        for n in range(64):
            g=b.copy();bits=[1,0]+[n>>(7-k)&1 for k in range(8)]+[bin(n).count('1')&1,1]
            for k,v in enumerate(bits):
                g[:y0,k*W//K:(k+1)*W//K]=255*v
            p.stdin.write(g.tobytes())
        p.stdin.close();p.wait()
    d=open(arq,'rb').read();m=b'\0\0\0\1\x46\1' if cod=='hevc' else b'\0\0\0\1\x09';c=[];i=0
    while (i:=d.find(m,i))>=0:c.append(i);i+=4
    q=[d[a:b] for a,b in zip(c,c[1:]+[len(d)])]
    x=q[0];cut=x.find(b'\0\0\1\x26' if cod=='hevc' else b'\0\0\1\x65');return q,x[:cut]
V={c:video(c) for c in ('hevc','h264')}
# loader: counts what the app sends
L=socket.create_server((IP,9021))
def loader():
    while 1:
        c,_=L.accept();n=0
        while (r:=c.recv(65536)):n+=len(r)
        if n:print('loader got',n,'bytes',flush=True)
print('ip',IP,flush=True)
threading.Thread(target=loader,daemon=True).start()
S=socket.create_server((IP,9768))
def som():
    while 1:
        c,_=S.accept();c.recv(32);t=0
        try:
            while 1:
                a=(np.sin(np.arange(t,t+480)*2*np.pi*440/48000)*.1).astype('<f4');t+=480;m=np.repeat(a,2).tobytes()
                c.sendall(struct.pack('<IBBHIHHQ',0x31435647,4,0,0,len(m),0,0,0).ljust(40,b'\0')+m);time.sleep(.01)
        except OSError:pass
threading.Thread(target=som,daemon=True).start()
if len(sys.argv)>1: time.sleep(float(sys.argv[1]))
print('connecting',flush=True)
def capa(i):
    im=Image.new('RGB',(512,512),(40*i%255,90,200-30*i));ImageDraw.Draw(im).ellipse((80,80,430,430),fill=(255,200,40*i));o=io.BytesIO();im.save(o,'PNG');return o.getvalue()
b=socket.create_connection((IP,47362));nx=lambda t,m:b.sendall(t+struct.pack('<I',len(m))+m)
nx(b'NXOI',struct.pack('<I',1)+b'en-US'.ljust(8,b'\0'))
for i,n in enumerate(['Horizon Call of the Mountain™','No Man’s Sky','Beat Saber','Synapse','Paint the Town Red VR','Résidént Évil Village','Moss']):nx(b'NXJG',f'PPSA0{1000+i}'.encode().ljust(16,b'\0')+n.encode().ljust(128,b'\0')+capa(i))
nx(b'NXFM',b'');nx(b'NXVA',struct.pack('<I',0)+b'1.0.2'.ljust(16,b'\0'))
jogo=[b'']
def estado():
    while 1:nx(b'NXST',jogo[0].ljust(16,b'\0')+bytes(8));time.sleep(.5)
threading.Thread(target=estado,daemon=True).start()
def pedidos():
    z=b''
    while (r:=b.recv(4096)):
        z+=r
        while len(z)>=8 and len(z)>=8+struct.unpack_from('<I',z,4)[0]:
            t,z=z[:4],z[8+struct.unpack_from('<I',z,4)[0]:]
            if t==b'NXRL':print('log asked',flush=True);nx(b'NXRL',b'===== PS5 residente.log =====\n[1.0] chip: test 192.168.1.20\n'*3000)
threading.Thread(target=pedidos,daemon=True).start()
time.sleep(6)
c=socket.create_connection((IP,47360));c.setsockopt(6,1,1);c.sendall(b'FANH'+bytes(12));pose=[0,1.6,0,0,0,0,1];seq=0
def ctl():
    global pose,seq
    z=b''
    while (r:=c.recv(8192)):
        z+=r
        while len(z)>=80:
            m,z=z[:80],z[80:]
            if m[:4]==b'FAN1':seq=struct.unpack_from('<I',m,4)[0];pose=list(struct.unpack_from('<7f',m,24));c.sendall(b'FANR'+m[4:12]+bytes(4))
threading.Thread(target=ctl,daemon=True).start()
jogo[0]=b'PPSA01000'
if len(sys.argv)>2: time.sleep(float(sys.argv[2]))
v=socket.create_connection((IP,47361));v.setsockopt(6,1,1);print('first from app',v.recv(64)[:4],flush=True)
pac=lambda t,k,m:struct.pack('<IBBHIHHQ',0x31435647,t,k,W,len(m),H,0,time.perf_counter_ns()).ljust(40,b'\0')+m
for cod in ('hevc','h264','hevc'):
    q,cab=V[cod];v.sendall(pac(1,0,cab));t0=time.time();n=0
    while time.time()-t0<9:
        k=n%64;c.sendall(b'FANQ'+struct.pack('<IIBBBB',k,seq,0,0,1,0)+struct.pack('<11f',*pose,1.235,1.327,1.327,1.428).ljust(48,b'\0'))
        v.sendall(pac(3,int(k%32==0),q[k]));n+=1;time.sleep(1/15)
    print('sent',cod,n,flush=True)
os._exit(0)
