#!/bin/bash
# FrameFive: rest mode, on Linux
set -e; cd "$(dirname "$0")"; T=$(mktemp -d); trap 'rm -rf $T' EXIT
sed -n '/^#define DESCANSO_ACORDAR_MS/,/^int main/p' ../residente/main.c | tr -d '\r' | sed '$d' > $T/sono_corte.h
cc -std=gnu11 -I$T -Wall -Wno-unused -o $T/s teste_sono.c -lpthread && $T/s
cc -std=gnu11 -w -I../captura -o $T/c teste_captura_porta.c -Wl,--unresolved-symbols=ignore-all -no-pie -lpthread && $T/c
