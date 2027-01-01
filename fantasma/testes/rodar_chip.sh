#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# chip.c e codificar.c no PC (WSL), com um chip de mentira. sh testes/rodar_chip.sh
cd "$(dirname "$0")" && mkdir -p ../build/testes && gcc -std=gnu11 -w -O2 -g -fsanitize=address -msse2 -DNDEBUG -DH264E_MAX_THREADS=4 \
    -DH264E_SVC_API=0 -DFAN_FRAME_US_PADRAO=16667u -include time.h -I../src -I../engine/media/include -I../engine/include \
    teste_chip.c -o ../build/testes/teste_chip -lpthread -lm && ASAN_OPTIONS=detect_leaks=0 ../build/testes/teste_chip
