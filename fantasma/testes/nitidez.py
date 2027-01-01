# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
"""python testes/nitidez.py gerar | medir   (na pasta fantasma; precisa de numpy)
gerar: um olho de teste, com letras e linhas, e a TV antiga e a nova, em build/nitidez.
medir: compara o que a pagina desenhou (velha_tela.png, nova_tela.png, 1440x1584, o
olho esquerdo do Quest 2) com a mesma vista tirada direto da imagem do jogo."""
import subprocess, sys
import numpy as np
WSL=['wsl','-d','Ubuntu-24.04','--'] if sys.platform=='win32' else []
D='build/nitidez/'; N=4096; G=(1.84,.95,1.33,1.33); Q=(.933,1.0,1.111,1.192); W,H=1440,1584
def letras():
    r=np.random.default_rng(7); im=np.full((N,N,3),40,np.uint8)
    for esc,y0 in ((3,0),(4,24),(6,56)):                 # "letras": blocos 5x7 ao acaso, de 3, 4 e 6 pontos por traco
        for y in range(y0,N-7*esc,112):
            for x in range(0,N-6*esc,6*esc):
                m=np.kron(r.random((7,5))<.5,np.ones((esc,esc),bool)); im[y:y+7*esc,x:x+5*esc][m]=(235,235,225)
    im[N//2-2:N//2+2]=(0,200,0); c=int(N*G[0]/(G[0]+G[1])); im[:,c-2:c+2]=(200,0,0)
    return im
if sys.argv[1]=='gerar':
    import math,os; os.makedirs(D,exist_ok=True); letras().tofile(D+'olho.rgb')
    f=[math.tan(math.atan(x)+math.radians(g)) for x,g in zip(Q,(5,5,3,3))]
    subprocess.run([*WSL,'gcc','-O2','testes/nitidez.c','build/modulo/espelho_pc.o','-o','build/testes/nitidez','-lm'],check=True)
    for k in ('0','0.7','1.2'):
        subprocess.run([*WSL,'build/testes/nitidez',D+'olho.rgb',D+'velha.rgb',D+f'nova{k}.rgb',*map(str,f),k],check=True)
    print('tangentes',f)
else:
    o=np.fromfile(D+'olho.rgb',np.uint8).reshape(N,N,3)[...,1].astype(np.float32)
    c=np.zeros((N+1,N+1)); c[1:,1:]=o.cumsum(0,dtype=np.float64).cumsum(1)
    xs=(-Q[0]+np.arange(W+1)/W*(Q[0]+Q[1])+G[0])/(G[0]+G[1])*N; ys=(-Q[2]+np.arange(H+1)/H*(Q[2]+Q[3])+G[2])/(G[2]+G[3])*N
    def s(y,x):                                          # soma ate (y,x), com fracao: media exata de area
        i=np.minimum(x.astype(int),N-1); j=np.minimum(y.astype(int),N-1); a=(x-i)[None]; b=(y-j)[:,None]
        return (c[np.ix_(j,i)]*(1-a)+c[np.ix_(j,i+1)]*a)*(1-b)+(c[np.ix_(j+1,i)]*(1-a)+c[np.ix_(j+1,i+1)]*a)*b
    t=s(ys,xs); ideal=(t[1:,1:]-t[:-1,1:]-t[1:,:-1]+t[:-1,:-1])/np.outer(np.diff(ys),np.diff(xs))
    ideal.astype(np.uint8).tofile(D+'ideal.gray')
    x=np.abs((np.arange(W)+.5)/W*(Q[0]+Q[1])-Q[0])[None]; y=np.abs((np.arange(H)+.5)/H*(Q[2]+Q[3])-Q[2])[:,None]; r=np.hypot(x,y)
    for n in sys.argv[2:]:
        t=np.fromfile(D+n+'_tela.gray',np.uint8).reshape(H,W).astype(float)
        print(n,' '.join(f'{nome}: erro {np.sqrt(((t-ideal)[m]**2).mean()):.1f}, semelhanca {np.corrcoef(t[m],ideal[m])[0,1]:.3f};' for nome,m in (('centro 15 graus',r<.27),('ate 30',(r>=.27)&(r<.58)),('borda',r>=.58))))
