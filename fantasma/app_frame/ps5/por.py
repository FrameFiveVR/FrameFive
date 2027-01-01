import sys,struct
of,novo,sai=sys.argv[1:4]
b=bytearray(open(of,'rb').read()); m=open(novo,'rb').read()
o=0x24000+(0x2a1c0-0x20000); n=0x791f0-0x2a1c0
assert b[o:o+4]==b'\x7fELF' and len(m)<=n,(len(m),n)
b[o:o+n]=m+bytes(n-len(m)); open(sai,'wb').write(b)
a=open(of,'rb').read(); d=[i for i in range(len(a)) if a[i]!=b[i]]
print('size same',len(a)==len(b),'changed only inside',hex(o),hex(o+n),':',o<=d[0] and d[-1]<o+n, 'room left',n-len(m))
