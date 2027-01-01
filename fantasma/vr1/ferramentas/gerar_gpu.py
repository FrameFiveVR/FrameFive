#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# nexo/gpu_yuv.c para a placa do PS4 (gfx701). O clang do Windows faz o texto intermediario; a libLLVM do Ubuntu (WSL)
# monta o programa. As regras sao as de ghost/ps4/tools/gcn_cc.py.
# Uso (WSL): gerar_gpu.py <entrada.ll> <saida.h> <nome>
import re, sys, importlib.util, types
from pathlib import Path
R = Path(__file__).resolve().parents[2]
f = (R / 'modulo/gerar_espelho.py').read_text(encoding='utf8')
m = types.ModuleType('montador')                      # so as funcoes de montar, sem gerar o espelho
m.__file__ = str(R / 'modulo/gerar_espelho.py')
exec(compile(f[:f.index("\nbase = (AQUI")], m.__file__, 'exec'), m.__dict__)

ir, sai, nome = Path(sys.argv[1]).read_text(encoding='utf8'), Path(sys.argv[2]), sys.argv[3]
ir = re.sub(r'^(target datalayout|source_filename|attributes #|!).*\n', '', ir, flags=re.M)
ir = re.sub(r'\b([su]itofp|fpto[su]i|fpext|fptrunc)( (?:fast|nnan|ninf|nsz|arcp|contract|afn|reassoc|nneg))+', r'\1', ir)   # a libLLVM 20 nao le isso
ir = re.sub(r' #\d+', '', re.sub(r', ![\w.]+ !\d+', '', ir))
ir, n = re.subn(r'^define [^@]*void @entrada\(ptr addrspace\(4\) ([^%]*)%0, i32 ([^%]*)%1, i32 ([^%]*)%2, i32 ([^%]*)%3, i32 ([^%]*)%4\)[^{]*\{',
                'define amdgpu_cs void @entrada(ptr addrspace(4) inreg %0, i32 inreg %1, i32 inreg %2, i32 %3, i32 %4) #0 {', ir, flags=re.M)
assert n == 1, 'nao achei a entrada'
assert len(re.findall(r'^define ', ir, flags=re.M)) == 1, 'sobrou funcao'
ir += '\nattributes #0 = { "target-cpu"="gfx701" "amdgpu-flat-work-group-size"="64,64" }\n'
asm, obj = (m.emitir(t, ir, b'amdgcn-amd-amdpal', b'gfx701', b'') for t in (0, 1))
asm = asm.decode()
sai.with_suffix('.s').write_text(asm)
ruim = re.search(r'^\s+(s_getpc|s_swappc|scratch_|flat_)\w*', asm, flags=re.M)
assert not ruim, ruim
assert re.search(r'\.scratch_memory_size: 0\b', asm), 'usa memoria de rascunho'
v, s = (int(re.search(rf'\.{k}_count:\s+(0x[0-9a-f]+|\d+)', asm).group(1), 0) for k in ('vgpr', 'sgpr'))
cod = m.secoes(obj)['.text']
cod += b'\0' * (-len(cod) % 4)
w = [int.from_bytes(cod[i:i + 4], 'little') for i in range(0, len(cod), 4)]
sai.write_text(f'/* gerado por vr1/ferramentas/gerar_gpu.py */\n#pragma once\n#define {nome.upper()}_VGPRS {v}\n#define {nome.upper()}_SGPRS {s}\n'
               f'static const u32 {nome}[{len(w)}] = {{\n' + ''.join('    ' + ' '.join(f'0x{x:08x},' for x in w[i:i + 8]) + '\n' for i in range(0, len(w), 8)) + '};\n')
print(f'gpu_yuv: {len(w)} palavras, {v} VGPRs, {s} SGPRs')
