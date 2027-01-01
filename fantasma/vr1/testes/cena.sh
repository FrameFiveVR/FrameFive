#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# Uma cena, no Ubuntu, numa rede so dela: cena.sh <pasta> <cena>
[ "${3:-}" = dentro ] || exec unshare -rn bash "$0" "$1" "$2" dentro
ip link set lo up; ulimit -c 0
python3 -I vr1/testes/quest_falso.py $1/$2 9 1.5 & Q=$!
timeout 40 $1/jogo 9 $2 > $1/$2/jogo.txt 2>&1; R=$?
[ $R = 0 ] || kill $Q
wait $Q; echo "saida do jogo: $R"; exit $R
