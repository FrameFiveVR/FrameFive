#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# Fotografa todas as telas do menu num Quest ligado por adb, sem abrir o app. bash testes/prova_menu/rodar.sh <adb> <aparelho> <pasta>
set -euo pipefail
cd "$(dirname "$0")"; ADB="$1"; Q="$2"; D="$3"; S=/c/Android/Sdk; T="$S/ndk/29.0.14206865/toolchains/llvm/prebuilt/windows-x86_64/bin"
J="$(ls -d "/c/Program Files/Java/jdk-"* | sort | tail -1)/bin"; B="$D/obj"; mkdir -p "$B"; L=/data/local/tmp/nexo
"$T/clang.exe" --target=aarch64-linux-android29 -std=gnu11 -O1 -fPIC -shared -DANDROID -I../../app_quest/src -I../../app_quest/terceiros/openxr/include \
  prova.c ../../app_quest/src/tela.c ../../app_quest/src/diario.c -o "$B/libprova.so" -llog -lGLESv3 -ljnigraphics -lm -Wl,--no-undefined
"$J/javac.exe" --release 11 -nowarn -d "$(cygpath -w "$B")" Prova.java
"$J/java.exe" -cp "$(cygpath -w "$S/build-tools/36.0.0/lib/d8.jar")" com.android.tools.r8.D8 --min-api 29 --output "$(cygpath -w "$B")" "$(cygpath -w "$B/Prova.class")"
export MSYS_NO_PATHCONV=1; W="$(cygpath -w "$B")"
"$ADB" -s "$Q" shell "rm -rf $L; mkdir -p $L"
"$ADB" -s "$Q" push "$W\\libprova.so" "$W\\classes.dex" $L/ >/dev/null
"$ADB" -s "$Q" shell "cd $L && CLASSPATH=$L/classes.dex timeout 40 app_process / Prova $L; rm -f classes.dex libprova.so; gzip -1 *.rgba"
rm -rf "$D/telas"; "$ADB" -s "$Q" pull $L "$(cygpath -w "$D")\\telas" >/dev/null; "$ADB" -s "$Q" shell "rm -rf $L"
python - "$(cygpath -w "$D")" <<'P'
import sys, glob, gzip, os, re
from PIL import Image
for f in glob.glob(sys.argv[1] + '/telas/**/*.rgba.gz', recursive=True):
    n, w, h = re.match(r'(.*)_(\d+)x(\d+)\.rgba\.gz', os.path.basename(f)).groups()
    i = Image.frombytes('RGBa', (int(w), int(h)), gzip.open(f).read()).convert('RGBA')
    fundo = Image.new('RGBA', i.size, (70, 80, 90, 255)); fundo.alpha_composite(i)
    fundo.convert('RGB').resize((int(w) * 2 // 3, int(h) * 2 // 3)).save(f'{sys.argv[1]}/{n}.png'); os.remove(f)
P
ls "$D"/*.png | wc -l
