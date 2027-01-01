#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# Monta espelho.ll com a libLLVM do Ubuntu (WSL): para a GPU do PS5 (gfx1013,
# wave32) -> espelho_gpu.h; para o PC -> espelho_pc.o, que o teste usa.
import ctypes as C, struct, sys
from pathlib import Path

AQUI = Path(__file__).resolve().parent
L = C.CDLL('libLLVM.so.20.1')
P = C.c_void_p
for n in ('LLVMContextCreate LLVMCreateMemoryBufferWithMemoryRangeCopy LLVMCreateTargetMachine '
          'LLVMGetBufferStart').split():
    getattr(L, n).restype = P
L.LLVMGetBufferSize.restype = C.c_size_t

def montar(*a):
    return {t: emitir(t, *a) for t in (0, 1)}          # 0 = texto, 1 = objeto; emitir gasta o modulo

def emitir(tipo, texto, triplo, cpu, extras):
    for a in (('AMDGPU', 'X86')):
        for k in ('TargetInfo', 'Target', 'TargetMC', 'AsmPrinter', 'AsmParser'):
            getattr(L, f'LLVMInitialize{a}{k}')()
    erro = C.c_char_p()
    ctx = P(L.LLVMContextCreate())
    b = texto.encode()
    buf = P(L.LLVMCreateMemoryBufferWithMemoryRangeCopy(b, C.c_size_t(len(b)), b'espelho'))
    mod = P()
    if L.LLVMParseIRInContext(ctx, buf, C.byref(mod), C.byref(erro)):
        sys.exit('IR: ' + erro.value.decode())
    alvo = P()
    if L.LLVMGetTargetFromTriple(triplo, C.byref(alvo), C.byref(erro)):
        sys.exit('alvo: ' + erro.value.decode())
    tm = P(L.LLVMCreateTargetMachine(alvo, triplo, cpu, extras, 2, 2, 0))   # O2, PIC
    L.LLVMCreatePassBuilderOptions.restype = P
    L.LLVMRunPasses.restype = P
    op = P(L.LLVMCreatePassBuilderOptions())
    if L.LLVMRunPasses(mod, b'default<O2>', tm, op):
        sys.exit('passes')
    ob = P()
    if L.LLVMTargetMachineEmitToMemoryBuffer(tm, mod, tipo, C.byref(erro), C.byref(ob)):
        sys.exit('emitir: ' + erro.value.decode())
    return C.string_at(L.LLVMGetBufferStart(ob), L.LLVMGetBufferSize(ob))

def secoes(o):
    shoff, = struct.unpack_from('<Q', o, 0x28)
    n, strx = struct.unpack_from('<HH', o, 0x3c)
    s = [struct.unpack_from('<IIQQQQIIQQ', o, shoff + i * 64) for i in range(n)]
    nomes = o[s[strx][4]:]
    return {nomes[x[0]:nomes.index(b'\0', x[0])].decode(): o[x[4]:x[4] + x[5]] for x in s if x[1] != 8}

base = (AQUI / 'espelho.ll').read_text(encoding='utf8')
# O tamanho da imagem do streaming nao fica mais no programa: espelho.c poe na tabela a cada quadro
# (palavras 98..105), porque ele muda com o ritmo do jogo. Aqui so confere as regras dos tamanhos.
# A pagina do Quest corta por proporcao: faixa = 5% da altura, casas = 1/36 da largura, cada olho =
# metade da largura e o resto da altura.
import re
_c = (AQUI / 'espelho.c').read_text(encoding='utf8')
for _n in ('STREAM', 'STREAM60'):
    LARG = int(re.search(rf'#define {_n}_LARG (\d+)u', _c).group(1))
    ALT = int(re.search(rf'#define {_n}_ALT (\d+)u', _c).group(1))
    assert LARG % 16 == 0 and ALT % 16 == 0, f'{_n}: multiplos de 16 (o H.264 le o YUV direto)'
    FAIXA = round(ALT * 0.05)
    assert FAIXA == (ALT * 5 + 50) // 100, 'a conta da faixa em espelho.c'
    print(f'espelho do streaming ({_n}): {LARG}x{ALT}, faixa {FAIXA}, olho {LARG // 2}x{ALT - FAIXA}')
decl2 = 'declare float @curva(i32, i32, float, ptr addrspace(4))\n'
decl = 'declare <4 x float> @amostra(i32, float, float, ptr addrspace(4))\n'
assert base.count(decl) == 1 and base.count(decl2) == 1

ramos = ''.join(f'''
r{k}:
  %p{k} = getelementptr i32, ptr addrspace(4) %t, i32 {64 + 8 * k if k < 4 else 176 + 8 * (k - 4)}
  %t{k} = load <8 x i32>, ptr addrspace(4) %p{k}, align 16, !invariant.load !0
  %c{k} = call float @llvm.amdgcn.image.sample.lz.1d.f32.f32(i32 1, float %u, <8 x i32> %t{k}, <4 x i32> %s, i1 false, i32 0, i32 0)
  ret float %c{k}''' for k in range(8))   # 0..3 as curvas do mundo (palavra 64); 4..7 as da camada de cima (176)
gpu = base.replace(decl2, '''
declare float @llvm.amdgcn.image.sample.lz.1d.f32.f32(i32, float, <8 x i32>, <4 x i32>, i1, i32, i32)
define float @curva(i32 %e, i32 %eixo, float %u, ptr addrspace(4) %t) alwaysinline {
  %ps = getelementptr i32, ptr addrspace(4) %t, i32 24
  %s = load <4 x i32>, ptr addrspace(4) %ps, align 16, !invariant.load !0
  %e2 = mul i32 %e, 2
  %k = add i32 %e2, %eixo
  switch i32 %k, label %r0 [ i32 1, label %r1
 i32 2, label %r2
 i32 3, label %r3
 i32 4, label %r4
 i32 5, label %r5
 i32 6, label %r6
 i32 7, label %r7 ]''' + ramos + '\n}\n').replace(decl, '''
declare <4 x float> @llvm.amdgcn.image.sample.lz.2d.v4f32.f32(i32, float, float, <8 x i32>, <4 x i32>, i1, i32, i32)
declare void @llvm.amdgcn.image.store.2d.v4f32.i32(<4 x float>, i32, i32, i32, <8 x i32>, i32, i32)
define <4 x float> @amostra(i32 %e, float %u, float %v, ptr addrspace(4) %t) alwaysinline {
  %ps = getelementptr i32, ptr addrspace(4) %t, i32 24
  %s = load <4 x i32>, ptr addrspace(4) %ps, align 16, !invariant.load !0
  ; 0 e 1: os olhos do mundo (palavras 0 e 8); 2 e 3: os da camada de cima (152 e 160)
  switch i32 %e, label %q [ i32 1, label %d
 i32 2, label %ce
 i32 3, label %cd2
 i32 4, label %cav ]
cav:
  %pcv = getelementptr i32, ptr addrspace(4) %t, i32 208
  %tcv = load <8 x i32>, ptr addrspace(4) %pcv, align 16, !invariant.load !0
  %ccv = call <4 x float> @llvm.amdgcn.image.sample.lz.2d.v4f32.f32(i32 15, float %u, float %v, <8 x i32> %tcv, <4 x i32> %s, i1 false, i32 0, i32 0)
  ret <4 x float> %ccv
q:
  %tq = load <8 x i32>, ptr addrspace(4) %t, align 16, !invariant.load !0
  %cq = call <4 x float> @llvm.amdgcn.image.sample.lz.2d.v4f32.f32(i32 15, float %u, float %v, <8 x i32> %tq, <4 x i32> %s, i1 false, i32 0, i32 0)
  ret <4 x float> %cq
d:
  %pd = getelementptr i32, ptr addrspace(4) %t, i32 8
  %td = load <8 x i32>, ptr addrspace(4) %pd, align 16, !invariant.load !0
  %cd = call <4 x float> @llvm.amdgcn.image.sample.lz.2d.v4f32.f32(i32 15, float %u, float %v, <8 x i32> %td, <4 x i32> %s, i1 false, i32 0, i32 0)
  ret <4 x float> %cd
ce:
  %pce = getelementptr i32, ptr addrspace(4) %t, i32 152
  %tce = load <8 x i32>, ptr addrspace(4) %pce, align 16, !invariant.load !0
  %cce = call <4 x float> @llvm.amdgcn.image.sample.lz.2d.v4f32.f32(i32 15, float %u, float %v, <8 x i32> %tce, <4 x i32> %s, i1 false, i32 0, i32 0)
  ret <4 x float> %cce
cd2:
  %pcd = getelementptr i32, ptr addrspace(4) %t, i32 160
  %tcd = load <8 x i32>, ptr addrspace(4) %pcd, align 16, !invariant.load !0
  %ccd = call <4 x float> @llvm.amdgcn.image.sample.lz.2d.v4f32.f32(i32 15, float %u, float %v, <8 x i32> %tcd, <4 x i32> %s, i1 false, i32 0, i32 0)
  ret <4 x float> %ccd
}
define amdgpu_cs void @entrada(ptr addrspace(4) inreg noundef %t, i32 inreg %gx, i32 inreg %gy, i32 %lx, i32 %ly) #0 {
  %pq98 = getelementptr i32, ptr addrspace(4) %t, i32 98
  %q98 = load i32, ptr addrspace(4) %pq98, align 4, !invariant.load !0
  %pq99 = getelementptr i32, ptr addrspace(4) %t, i32 99
  %q99 = load i32, ptr addrspace(4) %pq99, align 4, !invariant.load !0
  %pq103 = getelementptr i32, ptr addrspace(4) %t, i32 103
  %q103 = load i32, ptr addrspace(4) %pq103, align 4, !invariant.load !0
  %pq104 = getelementptr i32, ptr addrspace(4) %t, i32 104
  %q104 = load i32, ptr addrspace(4) %pq104, align 4, !invariant.load !0
  %pq105 = getelementptr i32, ptr addrspace(4) %t, i32 105
  %q105 = load i32, ptr addrspace(4) %pq105, align 4, !invariant.load !0
  %x0 = mul i32 %gx, 8
  %y0 = mul i32 %gy, 8
  %x = add i32 %x0, %lx
  %y = add i32 %y0, %ly
  ; Grava direto em YUV 4:2:0 (BT.601, faixa 16..235, a mesma conta que a CPU fazia), em tres planos
  ; lineares a partir do endereco na palavra 96 da tabela: Y (L x A), U e V (L/2 x A/2). O codificador
  ; le daqui sem converter nada. A cor de U e V e a do ponto de cima a esquerda de cada 2x2.
  %fora1 = icmp uge i32 %x, @LARG@
  %fora2 = icmp uge i32 %y, @ALT@
  %fora = or i1 %fora1, %fora2
  br i1 %fora, label %fim, label %dentro
dentro:
  %c = call <4 x float> @cor(i32 %x, i32 %y, ptr addrspace(4) %t)
  %pb = getelementptr i32, ptr addrspace(4) %t, i32 96
  %b64 = load i64, ptr addrspace(4) %pb, align 8, !invariant.load !0
  %base = inttoptr i64 %b64 to ptr addrspace(1)
  %cr = extractelement <4 x float> %c, i32 0
  %cg = extractelement <4 x float> %c, i32 1
  %cb = extractelement <4 x float> %c, i32 2
  %ri = call i32 @oito(float %cr)
  %gi = call i32 @oito(float %cg)
  %bi = call i32 @oito(float %cb)
  %y1 = mul i32 %ri, 66
  %y2 = mul i32 %gi, 129
  %y3 = mul i32 %bi, 25
  %y12 = add i32 %y1, %y2
  %y123 = add i32 %y12, %y3
  %y4 = add i32 %y123, 128
  %y5 = lshr i32 %y4, 8
  %yv = add i32 %y5, 16
  %yb = trunc i32 %yv to i8
  %linha = mul i32 %y, @LARG@
  %iy = add i32 %linha, %x
  %iy64 = zext i32 %iy to i64
  %py = getelementptr i8, ptr addrspace(1) %base, i64 %iy64
  store i8 %yb, ptr addrspace(1) %py, align 1
  %xy = or i32 %x, %y
  %par = and i32 %xy, 1
  %epar = icmp eq i32 %par, 0
  br i1 %epar, label %cores, label %fim
cores:
  %u1 = mul i32 %bi, 112
  %u2 = mul i32 %ri, 38
  %u3 = mul i32 %gi, 74
  %u12 = sub i32 %u1, %u2
  %u123 = sub i32 %u12, %u3
  %u4 = add i32 %u123, 128
  %u5 = ashr i32 %u4, 8
  %uv = add i32 %u5, 128
  %ub = trunc i32 %uv to i8
  %v1 = mul i32 %ri, 112
  %v2 = mul i32 %gi, 94
  %v3 = mul i32 %bi, 18
  %v12 = sub i32 %v1, %v2
  %v123 = sub i32 %v12, %v3
  %v4 = add i32 %v123, 128
  %v5 = ashr i32 %v4, 8
  %vv = add i32 %v5, 128
  %vb = trunc i32 %vv to i8
  %cy = lshr i32 %y, 1
  %cx = lshr i32 %x, 1
  %clinha = mul i32 %cy, @MEIA_LARG@
  %ic = add i32 %clinha, %cx
  %iu = add i32 %ic, @TAM_Y@
  %iv = add i32 %ic, @TAM_YU@
  %iu64 = zext i32 %iu to i64
  %iv64 = zext i32 %iv to i64
  %pu = getelementptr i8, ptr addrspace(1) %base, i64 %iu64
  %pv = getelementptr i8, ptr addrspace(1) %base, i64 %iv64
  store i8 %ub, ptr addrspace(1) %pu, align 1
  store i8 %vb, ptr addrspace(1) %pv, align 1
  br label %fim
fim:
  ret void
}
define internal i32 @oito(float %v) alwaysinline {
  %a = call float @llvm.maxnum.f32(float %v, float 0.0)
  %b = call float @llvm.minnum.f32(float %a, float 1.0)
  %c = fmul float %b, 255.0
  %d = fadd float %c, 0.5
  %i = fptoui float %d to i32
  ret i32 %i
}
declare float @llvm.minnum.f32(float, float)
attributes #0 = { "target-cpu"="gfx1013" "target-features"="+wavefrontsize32,-wavefrontsize64" }
!0 = !{}
''').replace('alwaysinline {', 'alwaysinline "target-cpu"="gfx1013" "target-features"="+wavefrontsize32,-wavefrontsize64" {')
for _k, _v in {'@LARG@': '%q98', '@ALT@': '%q99', '@MEIA_LARG@': '%q103', '@TAM_Y@': '%q104',
               '@TAM_YU@': '%q105'}.items():
    assert _k in gpu, _k
    gpu = gpu.replace(_k, _v)
assert not re.search(r'@[A-Z_]+@', gpu), 'sobrou numero para trocar' 
gpu = gpu.replace('define float @cod', 'define internal float @cod').replace('define float @mapa', 'define internal float @mapa').replace('define float @lugar', 'define internal float @lugar').replace('define float @curva', 'define internal float @curva').replace('define <4 x float>', 'define internal <4 x float>')
g = montar('target triple = "amdgcn-mesa-mesa3d"\n' + gpu, b'amdgcn-mesa-mesa3d', b'gfx1013', b'+wavefrontsize32,-wavefrontsize64')
B = AQUI.parent / 'build/modulo'
B.mkdir(parents=True, exist_ok=True)
(B / 'espelho_gpu.s').write_bytes(g[0])
s = secoes(g[1])
cfg = s['.AMDGPU.config']
reg = {a: b for a, b in struct.iter_unpack('<II', cfg)}
cod = s['.text']
cod += b'\0' * (-len(cod) % 4)
r1, r2 = reg[0xb848], reg[0xb84c]
r3 = reg.get(0xb8a0, 0)
w = struct.unpack(f'<{len(cod) // 4}I', cod)
assert b'.rel' not in b' '.join(k.encode() for k in s if 'text' in k), 'sobrou relocacao'
(B / 'espelho_gpu.h').write_text(
    '/* gerado por modulo/gerar_espelho.py a partir de modulo/espelho.ll (GPL-3.0-or-later) */\n'
    f'#define ESP_RSRC1 0x{r1:08x}u\n#define ESP_RSRC2 0x{r2:08x}u\n#define ESP_RSRC3 0x{r3:08x}u\n'
    'static const uint32_t k_espelho[] = {\n' +
    ''.join('    ' + ' '.join(f'0x{x:08x},' for x in w[i:i + 8]) + '\n' for i in range(0, len(w), 8)) + '};\n')
print(f'GPU: {len(w)} palavras, rsrc1 {r1:08x} rsrc2 {r2:08x} rsrc3 {r3:08x}', {hex(k): hex(v) for k, v in reg.items()})

pc = montar('target triple = "x86_64-pc-linux-gnu"\n' + base, b'x86_64-pc-linux-gnu', b'x86-64', b'')
(B / 'espelho_pc.o').write_bytes(pc[1])
