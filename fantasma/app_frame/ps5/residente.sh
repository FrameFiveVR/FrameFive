# Builds the PS5 resident (NexoVR-PS5.elf) on Linux: run in fantasma/, with build/modulo/modulo.elf and build/NexoVR-VR1.elf in place.
set -e; S="${PS5_PAYLOAD_SDK:?}"; B=build/modulo; mkdir -p build/captura $B
C=(--sysroot="$S" -target x86_64-sie-ps5 -isysroot "$S" -isystem "$S/target/include" -std=gnu11 -O2 -fno-stack-protector -fno-plt -Wall -fvisibility-nodllstorageclass=default -femulated-tls)
L=(-m elf_x86_64 -pie -T "$S/ldscripts/elf_x86_64.x" --eh-frame-hdr -z max-page-size=0x4000 -mllvm -emulated-tls -L "$S/target/lib")
for f in main gv_capture_server gv_avcap; do clang "${C[@]}" -Wno-unused-function -DGV_AVCAP_KERNEL_FW -c captura/$f.c -o build/captura/$f.o; done
ld.lld "${L[@]}" -o build/nexovr-capture.elf "$S/target/lib/crt1.o" build/captura/*.o -lc -lkernel_sys -lpthread -lSceLibcInternal -lSceNet --hash-style=gnu
R=(); for f in main pt vr1 biblioteca cabo cabo_chave cabo_ps5; do clang "${C[@]}" -Wextra -DFAN_FRAME_US_PADRAO=11111u -c residente/$f.c -o $B/res_$f.o; R+=($B/res_$f.o); done
ld.lld "${L[@]}" -o build/NexoVR-PS5.elf "$S/target/lib/crt1.o" "${R[@]}" -lc -lkernel_sys -lSceLibcInternal -lSceNet --hash-style=gnu
