#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# O cabo.c de verdade com o Quest de verdade no USB do PC (Git Bash). $1 = pasta da chave. Precisa do adb parado e dos ecos no Quest.
cd "$(dirname "$0")/.."; W() { MSYS_NO_PATHCONV=1 wsl -d Ubuntu-24.04 -- "$@"; }
D="$(W wslpath -a "$(pwd -W)")"; K="$(W wslpath -a "$1")"
W sh -c "VER=$VER timeout 45 '$D/build/testes/cabo_quest' 47398 '$K' 35" > "$1/console.log" 2>&1 &
echo "[$(($(date +%s)%1000))] inicio"; sleep 2; timeout 75 python -I testes/rele_usb.py 47398 "$(W hostname -I | cut -d" " -f1)" > "$1/rele.log" 2>&1 & R=$! 
sleep 3; echo "[$(($(date +%s)%1000))] medir"; W timeout 60 python3 "$D/testes/${2:-medir_cabo.py}" 15; echo "[$(($(date +%s)%1000))] mediu"; echo "--- console"; cat "$1/console.log" "$1/rele.log"
kill $R 2>/dev/null; wait
