#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# Monta espelho.ll com a libLLVM do Ubuntu (WSL): para a GPU do PS5 (gfx1013,
# wave32) -> espelho_tv_gpu.h; para o PC -> espelho_tv_pc.o, que o teste usa.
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

base = (AQUI / 'espelho_tv.ll').read_text(encoding='utf8')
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
declare <4 x float> @llvm.amdgcn.image.load.2d.v4f32.i32(i32, i32, i32, <8 x i32>, i32, i32)
define <4 x float> @amostra(i32 %e, float %u, float %v, ptr addrspace(4) %t) alwaysinline {
  %ps = getelementptr i32, ptr addrspace(4) %t, i32 24
  %s = load <4 x i32>, ptr addrspace(4) %ps, align 16, !invariant.load !0
  ; 0 e 1: os olhos do mundo (palavras 0 e 8); 2 e 3: os da camada de cima (152 e 160)
  switch i32 %e, label %q [ i32 1, label %d
 i32 2, label %ce
 i32 3, label %cd2 ]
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
  %x0 = mul i32 %gx, 8
  %y0 = mul i32 %gy, 8
  %x = add i32 %x0, %lx
  %y = add i32 %y0, %ly
  %po = getelementptr i32, ptr addrspace(4) %t, i32 16
  %to = load <8 x i32>, ptr addrspace(4) %po, align 16, !invariant.load !0
  ; 112: lousa dividida (modo hardware; 117 = meia altura). Em cima o quadro atual em meia altura; embaixo a metade de cima
  ; da imagem anterior da TV (120: a ficha dela), que e o quadro anterior.
  %pdv = getelementptr i32, ptr addrspace(4) %t, i32 112
  %dv = load i32, ptr addrspace(4) %pdv, align 4
  %div = icmp ne i32 %dv, 0
  br i1 %div, label %dividida, label %inteira
inteira:
  %c = call <4 x float> @cor(i32 %x, i32 %y, ptr addrspace(4) %t)
  %bgra = shufflevector <4 x float> %c, <4 x float> poison, <4 x i32> <i32 2, i32 1, i32 0, i32 3>
  call void @llvm.amdgcn.image.store.2d.v4f32.i32(<4 x float> %bgra, i32 15, i32 %x, i32 %y, <8 x i32> %to, i32 0, i32 0)
  ret void
dividida:
  ; 112 = 2: copia inteira da imagem da ficha 120 (o mesmo quadro, sem desenhar de novo)
  %cop = icmp eq i32 %dv, 2
  br i1 %cop, label %copia, label %lousa
copia:
  %pc = getelementptr i32, ptr addrspace(4) %t, i32 120
  %tc = load <8 x i32>, ptr addrspace(4) %pc, align 16, !invariant.load !0
  %cc = call <4 x float> @llvm.amdgcn.image.load.2d.v4f32.i32(i32 15, i32 %x, i32 %y, <8 x i32> %tc, i32 0, i32 0)
  call void @llvm.amdgcn.image.store.2d.v4f32.i32(<4 x float> %cc, i32 15, i32 %x, i32 %y, <8 x i32> %to, i32 0, i32 0)
  ret void
lousa:
  %pme = getelementptr i32, ptr addrspace(4) %t, i32 117
  %me = load i32, ptr addrspace(4) %pme, align 4
  %emcima = icmp ult i32 %y, %me
  br i1 %emcima, label %atual, label %anterior
atual:
  %y2 = mul i32 %y, 2
  %ca = call <4 x float> @cor(i32 %x, i32 %y2, ptr addrspace(4) %t)
  %ba = shufflevector <4 x float> %ca, <4 x float> poison, <4 x i32> <i32 2, i32 1, i32 0, i32 3>
  call void @llvm.amdgcn.image.store.2d.v4f32.i32(<4 x float> %ba, i32 15, i32 %x, i32 %y, <8 x i32> %to, i32 0, i32 0)
  ret void
anterior:
  %pp = getelementptr i32, ptr addrspace(4) %t, i32 120
  %tp = load <8 x i32>, ptr addrspace(4) %pp, align 16, !invariant.load !0
  %yp = sub i32 %y, %me
  %cp = call <4 x float> @llvm.amdgcn.image.load.2d.v4f32.i32(i32 15, i32 %x, i32 %yp, <8 x i32> %tp, i32 0, i32 0)
  call void @llvm.amdgcn.image.store.2d.v4f32.i32(<4 x float> %cp, i32 15, i32 %x, i32 %y, <8 x i32> %to, i32 0, i32 0)
  ret void
}
attributes #0 = { "target-cpu"="gfx1013" "target-features"="+wavefrontsize32,-wavefrontsize64" }
!0 = !{}
''').replace('alwaysinline {', 'alwaysinline "target-cpu"="gfx1013" "target-features"="+wavefrontsize32,-wavefrontsize64" {')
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
(B / 'espelho_tv_gpu.h').write_text(
    '/* gerado por modulo/gerar_espelho.py a partir de modulo/espelho.ll (GPL-3.0-or-later) */\n'
    f'#define TV_RSRC1 0x{r1:08x}u\n#define TV_RSRC2 0x{r2:08x}u\n#define TV_RSRC3 0x{r3:08x}u\n'
    'static const uint32_t k_espelho_tv[] = {\n' +
    ''.join('    ' + ' '.join(f'0x{x:08x},' for x in w[i:i + 8]) + '\n' for i in range(0, len(w), 8)) + '};\n')
print(f'GPU: {len(w)} palavras, rsrc1 {r1:08x} rsrc2 {r2:08x} rsrc3 {r3:08x}', {hex(k): hex(v) for k, v in reg.items()})

pc = montar('target triple = "x86_64-pc-linux-gnu"\n' + base, b'x86_64-pc-linux-gnu', b'x86-64', b'')
(B / 'espelho_tv_pc.o').write_bytes(pc[1])
