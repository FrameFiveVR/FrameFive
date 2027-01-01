; SPDX-License-Identifier: GPL-3.0-or-later
; A imagem do streaming (STREAM_LARG x STREAM_ALT de espelho.c): faixa de 5% da altura em
; cima com o codigo do quadro (casas de 1/36 da largura), e os dois olhos lado a lado embaixo.
; O tamanho vem da tabela (espelho.c escolhe por quadro: maior quando o jogo roda a 60). Cada olho sai so
; com o campo de visao pedido, e deformado: mais pontos no centro que na borda.
; A tabela (32 bits cada): 0 T# esquerdo, 8 T# direito, 16 T# da TV, 24 S#,
; 28 casas acesas, 29 bit 0 = a cor do jogo e linear, 30 1+k (k = forca do centro),
; 32 olho esquerdo x, 37 esquerdo y, 42 direito x, 47 direito y. Cada eixo sao 5
; numeros: centro na saida, centro na textura, escala, k/lado antes, k/lado depois.
; textura(f) = centro + s * escala / (1+k - |s| * lado), com s = f - centro.
; 52 recorte de cada olho (x, y, largura, altura), 64 quais eixos tem curva do jogo
; (bit olho*2 + eixo), 64 as curvas: T# de uma linha so, 8 por eixo, 16 por olho. A
; curva leva da posicao reta (0..1 no campo de visao) a posicao gravada na imagem.
; 96 endereco do YUV (64 bits); 98 largura, 99 altura, 100 faixa, 101 largura do olho, 102 altura
; do olho, 103 meia largura, 104 tamanho do Y, 105 tamanho do Y + U (os tres ultimos so a GPU usa).
; gerar_espelho.py troca @amostra e @entrada conforme o alvo (GPU ou PC).

declare <4 x float> @amostra(i32, float, float, ptr addrspace(4))
declare float @curva(i32, i32, float, ptr addrspace(4))
declare float @llvm.pow.f32(float, float)
declare float @llvm.maxnum.f32(float, float)

define float @codificar(float %c, i1 %linear) alwaysinline {
  %m = call float @llvm.maxnum.f32(float %c, float 0.0)
  %p = call float @llvm.pow.f32(float %m, float 0x3FDD1745E0000000)
  %r = select i1 %linear, float %p, float %c
  ret float %r
}

define float @mapa(float %f, i32 %i, ptr addrspace(4) %t) alwaysinline {
  %ics = add i32 %i, 0
  %pcs = getelementptr i32, ptr addrspace(4) %t, i32 %ics
  %cs = load float, ptr addrspace(4) %pcs, align 4
  %ict = add i32 %i, 1
  %pct = getelementptr i32, ptr addrspace(4) %t, i32 %ict
  %ct = load float, ptr addrspace(4) %pct, align 4
  %im = add i32 %i, 2
  %pm = getelementptr i32, ptr addrspace(4) %t, i32 %im
  %m = load float, ptr addrspace(4) %pm, align 4
  %ina = add i32 %i, 3
  %pna = getelementptr i32, ptr addrspace(4) %t, i32 %ina
  %na = load float, ptr addrspace(4) %pna, align 4
  %ind = add i32 %i, 4
  %pnd = getelementptr i32, ptr addrspace(4) %t, i32 %ind
  %nd = load float, ptr addrspace(4) %pnd, align 4
  %pk = getelementptr i32, ptr addrspace(4) %t, i32 30
  %k1 = load float, ptr addrspace(4) %pk, align 4
  %s = fsub float %f, %cs
  %antes = fcmp olt float %s, 0.0
  %neg = fneg float %s
  %abs = select i1 %antes, float %neg, float %s
  %n = select i1 %antes, float %na, float %nd
  %an = fmul float %abs, %n
  %den = fsub float %k1, %an
  %sm = fmul float %s, %m
  %q = fdiv float %sm, %den
  %r = fadd float %ct, %q
  ret float %r
}

define float @lugar(float %f, i32 %i, i32 %e, i32 %eixo, ptr addrspace(4) %t) alwaysinline {
inicio:
  %u = call float @mapa(float %f, i32 %i, ptr addrspace(4) %t)
  %pq = getelementptr i32, ptr addrspace(4) %t, i32 60
  %q = load i32, ptr addrspace(4) %pq, align 4
  %e2 = mul i32 %e, 2
  %b = add i32 %e2, %eixo
  %qs = lshr i32 %q, %b
  %q1 = and i32 %qs, 1
  %tem = icmp ne i32 %q1, 0
  br i1 %tem, label %com, label %fim
com:
  %w = call float @curva(i32 %e, i32 %eixo, float %u, ptr addrspace(4) %t)
  br label %fim
fim:
  %v = phi float [ %u, %inicio ], [ %w, %com ]
  %e4 = mul i32 %e, 4
  %ia = add i32 %e4, 52
  %ib = add i32 %ia, %eixo
  %ic = add i32 %ib, 2
  %pa = getelementptr i32, ptr addrspace(4) %t, i32 %ib
  %pl = getelementptr i32, ptr addrspace(4) %t, i32 %ic
  %a = load float, ptr addrspace(4) %pa, align 4
  %l = load float, ptr addrspace(4) %pl, align 4
  %vl = fmul float %v, %l
  %r = fadd float %a, %vl
  ret float %r
}

define <4 x float> @cor(i32 %x, i32 %y, ptr addrspace(4) %t) alwaysinline {
inicio:
  %plarg = getelementptr i32, ptr addrspace(4) %t, i32 98
  %larg = load i32, ptr addrspace(4) %plarg, align 4
  %pfaixa = getelementptr i32, ptr addrspace(4) %t, i32 100
  %faixa_n = load i32, ptr addrspace(4) %pfaixa, align 4
  %polarg = getelementptr i32, ptr addrspace(4) %t, i32 101
  %olarg = load i32, ptr addrspace(4) %polarg, align 4
  %poalt = getelementptr i32, ptr addrspace(4) %t, i32 102
  %oalt = load i32, ptr addrspace(4) %poalt, align 4
  %y1 = sub i32 %y, %faixa_n
  %dentro = icmp ult i32 %y1, %oalt
  br i1 %dentro, label %olho, label %faixa
faixa:
  %k36 = mul i32 %x, 36
  %k = udiv i32 %k36, %larg
  %pmask = getelementptr i32, ptr addrspace(4) %t, i32 28
  %mask = load i32, ptr addrspace(4) %pmask, align 4
  %k2 = and i32 %k, 31
  %bit = lshr i32 %mask, %k2
  %b1 = and i32 %bit, 1
  %aceso = icmp ne i32 %b1, 0
  ; o codigo ocupa so 7/10 da altura da faixa: a leitura do app na primeira linha da imagem mistura a de cima, e as
  ; casas brancas vazavam para a vista, esticadas acima da imagem do olho esquerdo (o app le no meio da faixa)
  %y10 = mul i32 %y, 10
  %f7 = mul i32 %faixa_n, 7
  %emcima = icmp ult i32 %y10, %f7
  %naslinha = icmp ult i32 %k, 12
  %a1 = and i1 %aceso, %emcima
  %a2 = and i1 %a1, %naslinha
  %v = select i1 %a2, float 1.0, float 0.0
  %f0 = insertelement <4 x float> <float 0.0, float 0.0, float 0.0, float 1.0>, float %v, i32 0
  %f1 = insertelement <4 x float> %f0, float %v, i32 1
  %f2 = insertelement <4 x float> %f1, float %v, i32 2
  ret <4 x float> %f2
olho:
  %dir = icmp uge i32 %x, %olarg
  %e = zext i1 %dir to i32
  %ex = mul i32 %e, %olarg
  %lx = sub i32 %x, %ex
  %e10 = mul i32 %e, 10
  %ix = add i32 %e10, 32
  %iy = add i32 %e10, 37
  %fx0 = uitofp i32 %lx to float
  %fy0 = uitofp i32 %y1 to float
  ; quatro leituras por ponto: a imagem do jogo e bem maior que a nossa
  %fxa = fadd float %fx0, 0.25
  %fxb = fadd float %fx0, 0.75
  %fya = fadd float %fy0, 0.25
  %fyb = fadd float %fy0, 0.75
  %folarg = uitofp i32 %olarg to float
  %foalt = uitofp i32 %oalt to float
  %gxa = fdiv float %fxa, %folarg
  %gxb = fdiv float %fxb, %folarg
  %gya = fdiv float %fya, %foalt
  %gyb = fdiv float %fyb, %foalt
  %ua = call float @lugar(float %gxa, i32 %ix, i32 %e, i32 0, ptr addrspace(4) %t)
  %ub = call float @lugar(float %gxb, i32 %ix, i32 %e, i32 0, ptr addrspace(4) %t)
  %va = call float @lugar(float %gya, i32 %iy, i32 %e, i32 1, ptr addrspace(4) %t)
  %vb = call float @lugar(float %gyb, i32 %iy, i32 %e, i32 1, ptr addrspace(4) %t)
  %c1 = call <4 x float> @amostra(i32 %e, float %ua, float %va, ptr addrspace(4) %t)
  %c2 = call <4 x float> @amostra(i32 %e, float %ub, float %va, ptr addrspace(4) %t)
  %c3 = call <4 x float> @amostra(i32 %e, float %ua, float %vb, ptr addrspace(4) %t)
  %c4 = call <4 x float> @amostra(i32 %e, float %ub, float %vb, ptr addrspace(4) %t)
  %c12 = fadd <4 x float> %c1, %c2
  %c34 = fadd <4 x float> %c3, %c4
  %c14 = fadd <4 x float> %c12, %c34
  %c = fmul <4 x float> %c14, <float 0.25, float 0.25, float 0.25, float 0.25>
  %pcima = getelementptr i32, ptr addrspace(4) %t, i32 128
  %tcima = load i32, ptr addrspace(4) %pcima, align 4
  %temcima = icmp ne i32 %tcima, 0
  br i1 %temcima, label %cima, label %junta
cima:
  ; a camada de cima (menus, textos): no mesmo campo de visao, sem as curvas do mundo; mistura pelo alfa dela
  %fxc = fadd float %fx0, 0.5
  %fyc = fadd float %fy0, 0.5
  %gxc = fdiv float %fxc, %folarg
  %gyc = fdiv float %fyc, %foalt
  %mu = call float @mapa(float %gxc, i32 %ix, ptr addrspace(4) %t)
  %mv = call float @mapa(float %gyc, i32 %iy, ptr addrspace(4) %t)
  %e8c = mul i32 %e, 8
  %ic0 = add i32 %e8c, 132
  %pc0 = getelementptr i32, ptr addrspace(4) %t, i32 %ic0
  %pc1 = getelementptr float, ptr addrspace(4) %pc0, i32 1
  %pc2 = getelementptr float, ptr addrspace(4) %pc0, i32 2
  %pc3 = getelementptr float, ptr addrspace(4) %pc0, i32 3
  %pc4 = getelementptr float, ptr addrspace(4) %pc0, i32 4
  %pc5 = getelementptr float, ptr addrspace(4) %pc0, i32 5
  %pc6 = getelementptr float, ptr addrspace(4) %pc0, i32 6
  %pc7 = getelementptr float, ptr addrspace(4) %pc0, i32 7
  %kax = load float, ptr addrspace(4) %pc0, align 4
  %kay = load float, ptr addrspace(4) %pc1, align 4
  %kbx = load float, ptr addrspace(4) %pc2, align 4
  %kby = load float, ptr addrspace(4) %pc3, align 4
  %fax = load float, ptr addrspace(4) %pc4, align 4
  %fay = load float, ptr addrspace(4) %pc5, align 4
  %fbx = load float, ptr addrspace(4) %pc6, align 4
  %fby = load float, ptr addrspace(4) %pc7, align 4
  ; frx, fry: o ponto no campo da camada de cima (0..1); as curvas dela (palavra 130, bit olho*2+eixo) levam a
  ; posicao reta para a gravada, como as do mundo; depois o recorte (kax, kay, kbx, kby = x, y, largura, altura)
  %fmx = fmul float %mu, %fbx
  %fmy = fmul float %mv, %fby
  %frx = fadd float %fax, %fmx
  %fry = fadd float %fay, %fmy
  %pq130 = getelementptr i32, ptr addrspace(4) %t, i32 130
  %q130 = load i32, ptr addrspace(4) %pq130, align 4
  %eb = mul i32 %e, 2
  %ebx = lshr i32 %q130, %eb
  %ebx1 = and i32 %ebx, 1
  %temcx = icmp ne i32 %ebx1, 0
  %eby = lshr i32 %ebx, 1
  %eby1 = and i32 %eby, 1
  %temcy = icmp ne i32 %eby1, 0
  %e2k = add i32 %e, 2
  %cvx = call float @curva(i32 %e2k, i32 0, float %frx, ptr addrspace(4) %t)
  %cvy = call float @curva(i32 %e2k, i32 1, float %fry, ptr addrspace(4) %t)
  %gx = select i1 %temcx, float %cvx, float %frx
  %gy = select i1 %temcy, float %cvy, float %fry
  %mux = fmul float %gx, %kbx
  %mvy = fmul float %gy, %kby
  %ouc = fadd float %kax, %mux
  %ovc = fadd float %kay, %mvy
  %e2c = add i32 %e, 2
  %co1 = call <4 x float> @amostra(i32 %e2c, float %ouc, float %ovc, ptr addrspace(4) %t)
  ; a transparencia do painel plano (palavra 131): 0 = cor ja multiplicada pelo alfa; 1 = cor inteira (multiplica
  ; aqui); 2 = sem transparencia (alfa 1)
  %coa = extractelement <4 x float> %co1, i32 3
  %pq131 = getelementptr i32, ptr addrspace(4) %t, i32 131
  %q131 = load i32, ptr addrspace(4) %pq131, align 4
  %opaco = icmp eq i32 %q131, 2
  %reto = icmp eq i32 %q131, 1
  %ca0 = select i1 %opaco, float 1.0, float %coa
  %fat = select i1 %reto, float %coa, float 1.0
  %fatv0 = insertelement <4 x float> undef, float %fat, i32 0
  %fatv = shufflevector <4 x float> %fatv0, <4 x float> undef, <4 x i32> zeroinitializer
  %co2f = fmul <4 x float> %co1, %fatv
  %co = insertelement <4 x float> %co2f, float %ca0, i32 3
  %d1 = fcmp oge float %frx, 0.0
  %d2 = fcmp ole float %frx, 1.0
  %d3 = fcmp oge float %fry, 0.0
  %d4 = fcmp ole float %fry, 1.0
  %d12 = and i1 %d1, %d2
  %d34 = and i1 %d3, %d4
  %cdentro = and i1 %d12, %d34
  %ca = select i1 %cdentro, float %ca0, float 0.0
  %cav0 = insertelement <4 x float> undef, float %ca, i32 0
  %cav = shufflevector <4 x float> %cav0, <4 x float> undef, <4 x i32> zeroinitializer
  ; alfa pre-multiplicado: cor de cima + mundo * (1 - alfa); a de cima limpa (0,0,0,0) deixa o mundo inteiro
  %cum = fsub <4 x float> <float 1.0, float 1.0, float 1.0, float 1.0>, %cav
  %cmix = fmul <4 x float> %c, %cum
  %cdo = select i1 %cdentro, <4 x float> %co, <4 x float> zeroinitializer
  %cm = fadd <4 x float> %cdo, %cmix
  br label %junta
junta:
  %cf0 = phi <4 x float> [ %c, %olho ], [ %cm, %cima ]
  ; diagnostico (palavra 129 != 0): olho esquerdo so o mundo, direito so a camada de cima
  %co2 = phi <4 x float> [ zeroinitializer, %olho ], [ %cdo, %cima ]
  %pav = getelementptr i32, ptr addrspace(4) %t, i32 232
  %av = load i32, ptr addrspace(4) %pav, align 4
  %temav = icmp ne i32 %av, 0
  br i1 %temav, label %aviso, label %fecho
aviso:
  ; o painel preso ao rosto, por cima de tudo (palavras 208..232 de espelho.c); 1 = cor ja multiplicada pelo alfa
  %afx = fadd float %fx0, 0.5
  %afy = fadd float %fy0, 0.5
  %agx = fdiv float %afx, %folarg
  %agy = fdiv float %afy, %foalt
  %amu = call float @mapa(float %agx, i32 %ix, ptr addrspace(4) %t)
  %amv = call float @mapa(float %agy, i32 %iy, ptr addrspace(4) %t)
  %ae8 = mul i32 %e, 8
  %aib = add i32 %ae8, 216
  %ap0 = getelementptr i32, ptr addrspace(4) %t, i32 %aib
  %ap1 = getelementptr float, ptr addrspace(4) %ap0, i32 1
  %ap2 = getelementptr float, ptr addrspace(4) %ap0, i32 2
  %ap3 = getelementptr float, ptr addrspace(4) %ap0, i32 3
  %ap4 = getelementptr float, ptr addrspace(4) %ap0, i32 4
  %ap5 = getelementptr float, ptr addrspace(4) %ap0, i32 5
  %ap6 = getelementptr float, ptr addrspace(4) %ap0, i32 6
  %ap7 = getelementptr float, ptr addrspace(4) %ap0, i32 7
  %a0 = load float, ptr addrspace(4) %ap0, align 4
  %a1v = load float, ptr addrspace(4) %ap1, align 4
  %a2v = load float, ptr addrspace(4) %ap2, align 4
  %a3v = load float, ptr addrspace(4) %ap3, align 4
  %a4v = load float, ptr addrspace(4) %ap4, align 4
  %a5v = load float, ptr addrspace(4) %ap5, align 4
  %a6v = load float, ptr addrspace(4) %ap6, align 4
  %a7v = load float, ptr addrspace(4) %ap7, align 4
  %amx = fmul float %amu, %a6v
  %amy = fmul float %amv, %a7v
  %arx = fadd float %a4v, %amx
  %ary = fadd float %a5v, %amy
  %atx = fmul float %arx, %a2v
  %aty = fmul float %ary, %a3v
  %au = fadd float %a0, %atx
  %avv = fadd float %a1v, %aty
  %ac = call <4 x float> @amostra(i32 4, float %au, float %avv, ptr addrspace(4) %t)
  %aa = extractelement <4 x float> %ac, i32 3
  %aopaco = icmp eq i32 %av, 3
  %areto = icmp eq i32 %av, 2
  %aa0 = select i1 %aopaco, float 1.0, float %aa
  %afat = select i1 %areto, float %aa, float 1.0
  %ad1 = fcmp oge float %arx, 0.0
  %ad2 = fcmp ole float %arx, 1.0
  %ad3 = fcmp oge float %ary, 0.0
  %ad4 = fcmp ole float %ary, 1.0
  %ad12 = and i1 %ad1, %ad2
  %ad34 = and i1 %ad3, %ad4
  %adentro = and i1 %ad12, %ad34
  %aal = select i1 %adentro, float %aa0, float 0.0
  %afz = select i1 %adentro, float %afat, float 0.0
  %aum = fsub float 1.0, %aal
  %aumv0 = insertelement <4 x float> undef, float %aum, i32 0
  %aumv = shufflevector <4 x float> %aumv0, <4 x float> undef, <4 x i32> zeroinitializer
  %afzv0 = insertelement <4 x float> undef, float %afz, i32 0
  %afzv = shufflevector <4 x float> %afzv0, <4 x float> undef, <4 x i32> zeroinitializer
  %afundo = fmul <4 x float> %cf0, %aumv
  %afrente = fmul <4 x float> %ac, %afzv
  %acm = fadd <4 x float> %afrente, %afundo
  br label %fecho
fecho:
  %cf = phi <4 x float> [ %cf0, %junta ], [ %acm, %aviso ]
  %psep = getelementptr i32, ptr addrspace(4) %t, i32 129
  %sep = load i32, ptr addrspace(4) %psep, align 4
  %sepb = icmp ne i32 %sep, 0
  %edir = icmp eq i32 %e, 1
  %eesq = icmp eq i32 %e, 0
  %so_cima = and i1 %sepb, %edir
  %so_mundo = and i1 %sepb, %eesq
  %cfa = select i1 %so_mundo, <4 x float> %c, <4 x float> %cf
  %cf2 = select i1 %so_cima, <4 x float> %co2, <4 x float> %cfa
  %pfl = getelementptr i32, ptr addrspace(4) %t, i32 29
  %fl = load i32, ptr addrspace(4) %pfl, align 4
  %fl1 = and i32 %fl, 1
  %lin = icmp ne i32 %fl1, 0
  %r = extractelement <4 x float> %cf2, i32 0
  %g = extractelement <4 x float> %cf2, i32 1
  %b = extractelement <4 x float> %cf2, i32 2
  %r2 = call float @codificar(float %r, i1 %lin)
  %g2 = call float @codificar(float %g, i1 %lin)
  %b2 = call float @codificar(float %b, i1 %lin)
  %o0 = insertelement <4 x float> <float 0.0, float 0.0, float 0.0, float 1.0>, float %r2, i32 0
  %o1 = insertelement <4 x float> %o0, float %g2, i32 1
  %o2 = insertelement <4 x float> %o1, float %b2, i32 2
  ret <4 x float> %o2
}
