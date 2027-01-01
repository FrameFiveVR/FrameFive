#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds for the Frame and makes the zip for the Frame, the ELF for the PS5 beside it, and the source archive. ./empacotar.sh <folder for the result>
# Needs what construir.sh needs. Another name or version: MARCA=.. VERSAO=..
set -euo pipefail
A="$(cd "$(dirname "$0")" && pwd)"; R="$A/../.."; D="$(cd "${1:?folder}" && pwd)"
N="${MARCA:-FrameFive}"; M="${N,,}"; W="$(sed -n 's/.*define FRAMEBRUG_VERSAO "\(.*\)".*/\1/p' "$A/../app_quest/src/comum.h")"; V="${VERSAO:-$W}"
"$A/construir.sh" arm64
T="$(mktemp -d)"; P="$T/$N"; mkdir "$P"; B="$A/build/arm64"
cp "$A"/pacote/* "$B"/*.ttf "$B/framefive-ps5.elf" "$R"/{LICENSE,NOTICE.md,CREDITS.md,THIRD_PARTY_NOTICES.md} "$P/"
cp "$A"/terceiros/licencas/* "$P/"
cp -r "$A/merk/steam" "$P/"
PV="$(sed -n 's/.*define FF_VERSAO "\(.*\)".*/\1/p' "$R/fantasma/residente/versao.h" | tr -d '\r')"; E="$D/$N-$PV.elf"; [ ! -e "$E" ] || { echo "$E is already there"; exit 1; }; mv "$P/framefive-ps5.elf" "$E"   # its own number; for the PS5, so not in the zip: that goes to the Frame as it is
cp "$B/$M" "$P/"; aarch64-linux-gnu-strip "$P/$M"
sed -i "s/$W/$V/g; s/FrameFive/$N/g; s/framefive/$M/g" "$P"/*.sh "$P/LEESMIJ.md"
[ "$N" = FrameFive ] || sed -i "1s/FrameFive/$N/" "$P/NOTICE.md"
rm "$P/installeren.sh" "$P/verwijderen.sh"   # for use without FrameDrop only
K="${V// /-}"; Z="$D/$N-$K.zip"; [ ! -e "$Z" ] || { echo "$Z is already there"; exit 1; }
(cd "$T" && zip -qr "$Z" "$N"); rm -r "$T"
git -C "$R" archive --prefix="${M}-$K/" -o "$D/$N-$K-source.tar.gz" HEAD
echo "ok: $Z"
