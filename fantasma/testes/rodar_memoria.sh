#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# espelho.c no PC (WSL), depois de construir_residente.sh: a memoria que o jogo entrega. sh testes/rodar_memoria.sh
set -e
cd "$(dirname "$0")"; mkdir -p ../build/testes
gcc -std=gnu11 -w -O1 -g -fsanitize=address -msse2 -DFAN_FRAME_US_PADRAO=16667u -I../src -I../modulo teste_memoria.c ../src/fantasma.c \
    -Wl,--unresolved-symbols=ignore-all -o ../build/testes/teste_memoria -lm -lpthread
ASAN_OPTIONS=detect_leaks=0 ../build/testes/teste_memoria
ASAN_OPTIONS=detect_leaks=0 ../build/testes/teste_memoria folga
