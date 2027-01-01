#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
# A juncao para jogos de PS VR1: build/NexoVR-VR1.elf (Ghost VR por dentro do jogo, NexoVR no lugar do PS VR2).
# Vai dentro do NexoVR-PS5.elf (construir_residente.sh). Nao fala com o console.
set -euo pipefail
cd "$(dirname "$0")"
S="${PS5_PAYLOAD_SDK:-D:/LPZ/toolchain/ps5-payload-sdk}"
LLVM="/c/Program Files/LLVM/bin"
W() { MSYS_NO_PATHCONV=1 wsl -d Ubuntu-24.04 -- "$@"; }
G=vr1/ghost/ps4; O=build/vr1; mkdir -p $O/a $O/n $O/p
esperar() { local p r=0; for p in "$@"; do wait $p || r=1; done; return $r; }

python -I vr1/ferramentas/gerar_nomes.py $G/agent $O vr1/nexo/importa.def
"$LLVM/clang" -target amdgcn-amd-amdpal -mcpu=gfx701 -O2 -nogpulib -ffast-math -S -emit-llvm -o $O/yuv.ll vr1/nexo/gpu_yuv.c
W python3 -I vr1/ferramentas/gerar_gpu.py $O/yuv.ll $O/gpu_yuv.h k_yuv

# o agente (gen1.c do Ghost VR fica de fora: agente.c responde no lugar)
AG=(-target x86_64-unknown-freebsd12 -ffreestanding -fno-builtin -nostdlib -fPIC -fvisibility=hidden -O2 -Wall -fno-stack-protector
    -fno-asynchronous-unwind-tables -fno-unwind-tables -mno-red-zone -std=gnu11 -fno-omit-frame-pointer -DNEXO ${CHIP_VR1:+-DNEXO_CHIP}
    -I$O -Ivr1/nexo -I$G/agent -Ivr1/ghost/core)
P=()
for f in $G/agent/*.c vr1/ghost/core/gvr_stats.c vr1/ghost/core/psvr1_optics.c $G/payload/rdna2gcn.c vr1/nexo/agente.c; do
    b=$(basename $f .c); [ $b = gen1 ] && continue
    X=(); [ $b = rdna2gcn ] && X=(-isystem $G/agent/compat)
    "$LLVM/clang" "${AG[@]}" ${X[@]+"${X[@]}"} -c $f -o $O/a/$b.o & P+=($!)
done
# o NexoVR dentro do agente
NX=(--sysroot="$S" -target x86_64-sie-ps5 -isysroot "$S" -isystem "$S/target/include" -std=gnu11 -O2 -DFAN_FRAME_US_PADRAO=11111u
    -fno-stack-protector -fno-plt -Wall -Wextra -Wno-unreachable-code-generic-assoc -fPIC -ffreestanding -fno-builtin -mno-red-zone
    -fvisibility=hidden -fvisibility-nodllstorageclass=hidden -DCAB_SEM_ARQUIVO)
for f in vr1/nexo/ponte.c src/fantasma.c src/cabeca.c src/cabeca_rede.c; do
    "$LLVM/clang" "${NX[@]}" -c $f -o $O/n/$(basename $f .c).o & P+=($!)
done
"$LLVM/clang" "${NX[@]}" -msse2 -DNDEBUG -DH264E_MAX_THREADS=4 -DH264E_SVC_API=0 -D__BYTE_ORDER=1234 -D__BIG_ENDIAN=4321 -w \
    -c modulo/codificar.c -o $O/n/codificar.o & P+=($!)
"$LLVM/clang" "${NX[@]}" -msse2 -DCHIP_SEM_ESPERA -Wno-unused-function -Wno-unreachable-code -c modulo/chip.c -o $O/n/chip.o & P+=($!)
esperar "${P[@]}"
mkdir -p $O/agent/build
"$LLVM/ld.lld" -pie --no-dynamic-linker -z max-page-size=0x4000 -z norelro --hash-style=sysv -e tgovr_hdr -o $O/agent/build/agent.elf $O/a/*.o $O/n/*.o
! "$LLVM/llvm-nm" -u $O/agent/build/agent.elf | grep . || { echo "ERRO: sobrou simbolo de fora"; exit 1; }

# o programa que o poe dentro do jogo
P=()
for f in main pt prepare live_elf selfpager fself rdna2gcn eboot_keep kernel_end crash_look tile_ends sensors; do
    "$LLVM/clang" --sysroot="$S" -target x86_64-sie-ps5 -isysroot "$S" -isystem "$S/target/include" -fvisibility-nodllstorageclass=default \
        -femulated-tls -fno-stack-protector -fno-plt -O2 -Wall -DNEXO ${CHIP_VR1:+-DNEXO_CHIP} "-DNEXO_AGENTE=\"$O/agent/build/agent.elf\"" -Ivr1/ghost/core -c $G/payload/$f.c -o $O/p/$f.o & P+=($!)
done
esperar "${P[@]}"
"$LLVM/ld.lld" -m elf_x86_64 -pie -T "$S/ldscripts/elf_x86_64.x" --eh-frame-hdr -z max-page-size=0x4000 -mllvm -emulated-tls \
    -L "$S/target/lib" -o build/NexoVR-VR1.elf "$S/target/lib/crt1.o" $O/p/*.o -lc -lkernel_sys -lpthread -lSceLibcInternal -lSceNet --hash-style=gnu
"$LLVM/llvm-nm" -D -u build/NexoVR-VR1.elf | awk '{print $2}' | tr '\n' ' '; echo
ls -l $O/agent/build/agent.elf build/NexoVR-VR1.elf
