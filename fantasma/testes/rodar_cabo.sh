#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# Testa o cabo sem aparelho nenhum. Roda no WSL: sh testes/rodar_cabo.sh
cd "$(dirname "$0")/.." && mkdir -p build/testes && gcc -std=gnu11 -Wall -Wextra -Wno-unused-parameter -O2 -g -fsanitize=address,undefined \
    testes/teste_cabo.c residente/cabo.c residente/cabo_chave.c -o build/testes/teste_cabo -lpthread || exit 1
P=$(mktemp -d); trap 'rm -rf "$P"' EXIT
build/testes/teste_cabo chave "$P" && python3 testes/confere_chave.py "$P" || exit 1
timeout 90 build/testes/teste_cabo 47399 "$P" 80 > "$P/log" 2>&1 & T=$!
timeout 80 python3 testes/quest_cabo_falso.py 47399; R=$?
wait $T; echo "--- lado do console"; tail -30 "$P/log"
grep -q "ERROR\|runtime error" "$P/log" && exit 1
grep -q "servico: certo" "$P/log" || { echo "ERRO: servico pelo cabo"; exit 1; }
exit $R
