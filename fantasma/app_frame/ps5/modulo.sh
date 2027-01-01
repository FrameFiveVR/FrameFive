# Builds modulo.elf on Linux (LLVM 20, run in fantasma/ after gerar_*.py); por.py then puts it, stripped but for fan_cabecalho, in the official 1.0.2 ELF.
set -e; S="${PS5_PAYLOAD_SDK:?}"; B=build/modulo
C=(--sysroot="$S" -target x86_64-sie-ps5 -isysroot "$S" -isystem "$S/target/include" -std=gnu11 -O2 -DFAN_FRAME_US_PADRAO=11111u -fno-stack-protector -fno-plt -Wall -Wextra -fPIC -ffreestanding -fno-builtin -mno-red-zone -fvisibility=hidden -fvisibility-nodllstorageclass=hidden)
O=()
for f in modulo/mini modulo/modulo modulo/espelho src/fantasma src/cabeca src/cabeca_rede; do o=$B/$(basename $f).o; O+=($o); clang "${C[@]}" -DCAB_SEM_ARQUIVO -DFAN_MEDIR_CODIFICADOR $TV -c $f.c -o $o; done
clang "${C[@]}" -msse2 -DNDEBUG -DH264E_MAX_THREADS=4 -DH264E_SVC_API=0 -D__BYTE_ORDER=1234 -D__BIG_ENDIAN=4321 -w -c modulo/codificar.c -o $B/codificar.o
clang "${C[@]}" -msse2 -c modulo/chip.c -o $B/chip.o; O+=($B/codificar.o $B/chip.o)
ld.lld -m elf_x86_64 -pie --no-dynamic-linker -z max-page-size=0x4000 -z separate-code -z norelro -z noexecstack -e 0 -o $B/modulo.elf "${O[@]}"
! llvm-nm -u $B/modulo.elf | grep .
