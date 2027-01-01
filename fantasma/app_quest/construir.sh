#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
# Monta o app do Quest sem Gradle: compila, empacota, alinha e assina.
#   bash fantasma/app_quest/construir.sh   ->  fantasma/app_quest/build/NexoVR.apk e NexoVR-Quest1.apk
# Os dois tem o mesmo programa; so muda a lista de aparelhos do manifesto (ver "Quest 1" abaixo).
set -euo pipefail

AQUI="$(cd "$(dirname "$0")" && pwd)"
SDK="${ANDROID_SDK:-/c/Android/Sdk}"
NDK="$SDK/ndk/29.0.14206865"
BT="$SDK/build-tools/36.0.0"
PLAT="$SDK/platforms/android-34/android.jar"
TC="$NDK/toolchains/llvm/prebuilt/windows-x86_64/bin"
CC="$TC/clang.exe --target=aarch64-linux-android29"
GLUE="$NDK/sources/android/native_app_glue"
JDK="${JAVA_HOME:-$(ls -d "/c/Program Files/Java/jdk-"* 2>/dev/null | sort | tail -1)}"
OXR="$AQUI/terceiros/openxr"
OXR_VER=1.1.65
B="$AQUI/build"
# o apksigner no Java 25 avisa de "metodo restrito" (e do Java, nao do app): filtra so isso
sem_java() { { grep -v -e "^WARNING: .*restricted method" -e "^WARNING: java.lang.System::loadLibrary" -e "^WARNING: Use --enable-native-access" -e "^WARNING: Restricted methods" -e "^$" || true; } >&2; }

for f in "$TC/clang.exe" "$BT/aapt2.exe" "$BT/zipalign.exe" "$PLAT" "$JDK/bin/keytool.exe" "$JDK/bin/jar.exe"; do
  [ -e "$f" ] || { echo "falta: $f"; exit 1; }
done
mkdir -p "$B/obj" "$B/apk/lib/arm64-v8a"

# -- o carregador do OpenXR (Khronos, Apache-2.0): baixado uma vez do Maven Central --
if [ ! -f "$OXR/arm64-v8a/libopenxr_loader.so" ]; then
  echo "baixando openxr_loader_for_android $OXR_VER (Maven Central)"
  D="$B/aar-$OXR_VER"; rm -rf "$D"; mkdir -p "$D"
  URL="https://repo1.maven.org/maven2/org/khronos/openxr/openxr_loader_for_android/$OXR_VER/openxr_loader_for_android-$OXR_VER.aar"
  curl -sfL -o "$D/loader.aar" "$URL"
  ESPERADO="$(curl -sfL "$URL.sha1" | cut -c1-40)"
  TEM="$(sha1sum "$D/loader.aar" | cut -c1-40)"
  [ "$ESPERADO" = "$TEM" ] || { echo "sha1 do AAR nao confere"; exit 1; }
  unzip -q -o "$D/loader.aar" "jni/arm64-v8a/libopenxr_loader.so" -d "$D"
  mkdir -p "$OXR/arm64-v8a"
  cp "$D/jni/arm64-v8a/libopenxr_loader.so" "$OXR/arm64-v8a/"
fi

# -- compilar ---------------------------------------------------------------------
AVISOS="-Wall -Wextra -Wshadow -Wno-missing-field-initializers"
CFLAGS="-std=gnu11 -O2 -fPIC -fvisibility=hidden -ffunction-sections -fdata-sections -DANDROID -I$AQUI/src -I$GLUE -I$OXR/include"
OBJS=()
for c in "$AQUI"/src/*.c; do
  o="$B/obj/$(basename "${c%.c}").o"
  $CC $CFLAGS $AVISOS -c "$c" -o "$o"
  OBJS+=("$o")
done
# a cola do NDK e de terceiros: compila como vem, sem os nossos avisos extras
$CC $CFLAGS -Wall -c "$GLUE/android_native_app_glue.c" -o "$B/obj/android_native_app_glue.o"
OBJS+=("$B/obj/android_native_app_glue.o")

LIB="$B/apk/lib/arm64-v8a"
$CC -shared -o "$LIB/libmain.so" "${OBJS[@]}" -L"$OXR/arm64-v8a" -lopenxr_loader \
  -landroid -llog -lEGL -lGLESv3 -lmediandk -laaudio -ljnigraphics -lm \
  -u ANativeActivity_onCreate -Wl,--no-undefined -Wl,--gc-sections -Wl,-z,max-page-size=16384 -Wl,--build-id=sha1
"$TC/llvm-strip.exe" --strip-unneeded "$LIB/libmain.so"
cp "$OXR/arm64-v8a/libopenxr_loader.so" "$LIB/"

# -- empacotar ----------------------------------------------------------------------
# o numero da versao tem de ser o mesmo no manifesto e no codigo
M="$(grep -o 'versionCode="[0-9]*"' "$AQUI/AndroidManifest.xml" | tr -dc 0-9)"; C="$(grep "define APP_CODIGO" "$AQUI/src/comum.h" | awk '{print $3}')"
[ "$M" = "$C" ] || { echo "versao diferente: manifesto $M, comum.h $C"; exit 1; }
# o icone, em um tamanho so (o Quest reduz bem)
R="$B/res/mipmap-xxxhdpi"; rm -rf "$B/res" "$B/res.zip"; mkdir -p "$R"
cp "$AQUI/../../marca/exportar/nexovr_icone_escuro_512.png" "$R/icone.png"
"$BT/aapt2.exe" compile --dir "$(cygpath -w "$B/res")" -o "$(cygpath -w "$B/res.zip")"

# Quest 1: o sistema dele parou no Android 10 e derruba o app ("Unknown device to support: quest3") se a lista tiver um
# aparelho mais novo que ele. Os outros precisam do proprio nome na lista, ou rodam como modelo antigo. Por isso, dois pacotes.
LISTA='quest|quest2|questpro|quest3|quest3s'
[ "$(grep -cF "android:value=\"$LISTA\"" "$AQUI/AndroidManifest.xml")" = 1 ] || { echo "a lista de aparelhos do manifesto mudou"; exit 1; }
mkdir -p "$B/quest1"
sed "s/android:value=\"$LISTA\"/android:value=\"quest|quest2\"/" "$AQUI/AndroidManifest.xml" > "$B/quest1/AndroidManifest.xml"
grep -qF 'android:value="quest|quest2"' "$B/quest1/AndroidManifest.xml"

# -- o pouco de Java (baixar e instalar a versao nova) e o programa do PS5, que vai dentro do app --
rm -rf "$B/java"; mkdir -p "$B/java" "$B/apk/assets"
"$JDK/bin/javac.exe" --release 11 -nowarn -Xlint:-options -cp "$(cygpath -w "$PLAT")" -d "$(cygpath -w "$B/java")" "$(cygpath -w "$AQUI/java/com/nexovr/app/Atualizador.java")" "$(cygpath -w "$AQUI/java/com/nexovr/app/Relato.java")"
"$JDK/bin/java.exe" -cp "$(cygpath -w "$BT/lib/d8.jar")" com.android.tools.r8.D8 --release --min-api 29 --lib "$(cygpath -w "$PLAT")" \
  --output "$(cygpath -w "$B/apk")" $(find "$B/java" -name '*.class' -exec cygpath -w {} \;)
V="$(grep 'define APP_VERSAO' "$AQUI/src/comum.h" | cut -d'"' -f2)"; ELF="$AQUI/../build/NexoVR-PS5.elf"
[ -f "$ELF" ] || { echo "falta o programa do PS5: rode construir_residente.sh antes"; exit 1; }
grep -qaF "NexoVR $V ready" "$ELF" || { echo "o programa do PS5 nao e da versao $V: rode construir_residente.sh"; exit 1; }
cp "$ELF" "$B/apk/assets/nexovr-ps5.elf"

montar() {   # manifesto, nome do pacote
rm -f "$B/base.apk" "$B/alinhado.apk" "$B/$2"
"$BT/aapt2.exe" link -o "$B/base.apk" --manifest "$(cygpath -w "$1")" -I "$(cygpath -w "$PLAT")" "$(cygpath -w "$B/res.zip")"
# as .so vao sem compressao (extractNativeLibs=false) e alinhadas em 16 KB
( cd "$B/apk" && "$JDK/bin/jar.exe" --update --no-compress --file "$(cygpath -w "$B/base.apk")" lib/arm64-v8a/libmain.so lib/arm64-v8a/libopenxr_loader.so && "$JDK/bin/jar.exe" --update --file "$(cygpath -w "$B/base.apk")" classes.dex assets/nexovr-ps5.elf )
"$BT/zipalign.exe" -P 16 -f 4 "$(cygpath -w "$B/base.apk")" "$(cygpath -w "$B/alinhado.apk")"

PATH="$JDK/bin:$PATH" "$BT/apksigner.bat" sign --ks "$(cygpath -w "$KS")" --ks-pass "file:$(cygpath -w "$SENHA")" --ks-key-alias nexovr \
  --out "$(cygpath -w "$B/$2")" "$(cygpath -w "$B/alinhado.apk")" 2> >(sem_java)
rm -f "$B/$2.idsig"

# conferir
"$BT/zipalign.exe" -c -P 16 4 "$(cygpath -w "$B/$2")" && echo "alinhamento: ok"
PATH="$JDK/bin:$PATH" "$BT/apksigner.bat" verify "$(cygpath -w "$B/$2")" 2> >(sem_java) && echo "assinatura: ok"
"$BT/aapt2.exe" dump badging "$(cygpath -w "$B/$2")" | head -20
echo "pronto: $B/$2 ($(du -k "$B/$2" | cut -f1) KB)"
}

# -- assinar com a chave do NexoVR ------------------------------------------------------
# Fica fora do projeto, na pasta da pessoa. Sem ela o app instalado nao aceita atualizacao: guarde uma copia.
CHAVE="$(cygpath "$USERPROFILE")/.nexovr"; KS="$CHAVE/nexovr.keystore"; SENHA="$CHAVE/senha.txt"
if [ ! -f "$KS" ]; then
  mkdir -p "$CHAVE"
  [ -f "$SENHA" ] || ( umask 077; head -c 24 /dev/urandom | base64 | tr -d '/+=\n' > "$SENHA" )
  "$JDK/bin/keytool.exe" -genkeypair -keystore "$(cygpath -w "$KS")" -storepass:file "$(cygpath -w "$SENHA")" -alias nexovr \
    -keyalg RSA -keysize 4096 -validity 20000 -dname "CN=NexoVR" >/dev/null 2>&1
  echo "chave nova criada em $CHAVE: guarde uma copia"
fi
montar "$AQUI/AndroidManifest.xml" NexoVR.apk
montar "$B/quest1/AndroidManifest.xml" NexoVR-Quest1.apk
