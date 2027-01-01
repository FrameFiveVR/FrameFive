# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# a assinatura e o texto publico do cabo_chave.c, conferidos com a conta do proprio Python e com o openssl
import base64,struct,sys,subprocess
p=sys.argv[1]; b=base64.b64decode(open(p+'/publica').read().split(' ')[0]); assert len(b)==524
pal,inv=struct.unpack('<II',b[:8]); n=int.from_bytes(b[8:264],'little'); rr=int.from_bytes(b[264:520],'little'); e=struct.unpack('<I',b[520:])[0]
assert pal==64 and e==65537 and n.bit_length()==2048 and rr==pow(2,4096,n) and (n*inv+1)%2**32==0
s=int.from_bytes(open(p+'/assinatura','rb').read(),'big'); m=pow(s,e,n).to_bytes(256,'big')
assert m==b'\0\1'+b'\xff'*218+b'\0'+bytes.fromhex('3021300906052b0e03021a05000414')+open(p+'/token','rb').read()
def der(t,c): l=len(c); return bytes([t])+(bytes([l]) if l<128 else bytes([0x82])+l.to_bytes(2,'big'))+c
i=lambda x: der(2,x.to_bytes(x.bit_length()//8+1,'big'))
spki=der(0x30,der(0x30,bytes.fromhex('06092a864886f70d0101010500'))+der(3,b'\0'+der(0x30,i(n)+i(e))))
open(p+'/pub.der','wb').write(spki)
r=subprocess.run(['openssl','pkeyutl','-verify','-pubin','-keyform','DER','-inkey',p+'/pub.der','-sigfile',p+'/assinatura','-in',p+'/token','-pkeyopt','digest:sha1'],capture_output=True,text=True)
print('chave certa;',r.stdout.strip(),r.stderr.strip()); sys.exit(r.returncode)
