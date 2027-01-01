#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# A queda do cabo, no PC (WSL), com a rede recusando o que o PS5 recusa a um jogo. [prazo.h antigo, para comparar]
cd "$(dirname "$0")" && mkdir -p ../build/testes
F="-std=gnu11 -w -O1 -g -msse2 -DNDEBUG -DH264E_MAX_THREADS=4 -DH264E_SVC_API=0 -DFAN_FRAME_US_PADRAO=11111u -include time.h -include string.h -I../modulo -I../src -I../engine/media/include -I../engine/include"
[ -n "$1" ] && F="$F -include $1"
gcc $F teste_religar.c -Wl,--wrap=fcntl,--wrap=setsockopt -Wl,--unresolved-symbols=ignore-all -o ../build/testes/teste_religar${1:+_antigo} -lpthread -lm && timeout 50 ../build/testes/teste_religar${1:+_antigo}
