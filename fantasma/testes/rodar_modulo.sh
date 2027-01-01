#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# No Ubuntu (WSL), depois de construir_residente.sh: roda no PC o mesmo modulo que entra no jogo.
set -e
cd "$(dirname "$0")"; mkdir -p ../build/testes
gcc -std=gnu11 -Wall -Wextra -O2 -g teste_modulo.c ../build/modulo/espelho_pc.o -o ../build/testes/teste_modulo -lm -lpthread
timeout 60 ../build/testes/teste_modulo ../build/modulo/modulo.elf ../build/eboot.elf
