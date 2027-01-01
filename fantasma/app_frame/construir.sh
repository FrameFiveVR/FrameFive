#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds FrameFive. ./construir.sh [arm64|x64-test]   needs: OXR_SDK=<Khronos OpenXR-SDK source>, NEXO_ELF=<framefive-ps5.elf>
# arm64: gcc/g++-aarch64-linux-gnu, on a system with glibc 2.39 or older (Ubuntu 24.04).  x64-test adds an FFmpeg software decoder.
set -euo pipefail
A="$(cd "$(dirname "$0")" && pwd)"; Q="$A/../app_quest"; ALVO="${1:-arm64}"; B="$A/build/$ALVO"
: "${OXR_SDK:?}"; mkdir -p "$B/obj" "$B/src" "$B/lib"
P=""; [ "$ALVO" = arm64 ] && P=aarch64-linux-gnu-
CC="${P}gcc"; CXX="${P}g++"
# the text the person reads says Steam Frame where it means the headset
cp "$Q"/src/*.[ch] "$B/src/"
rm "$B/src/tela.c"
sed -i -E 's/Quest 2 or newer/newer headsets/; s/ \(Quest [23]\)//g; s/(the|no|do|um|this|THIS|THE) (Quest|QUEST)( 3)?\b([^"]*")/\1 Steam Frame\4/g; s/2\. Plug in the cable or join the same network/2. Join the same Wi-Fi network/; s/, or plug in the cable"/"/; s/Connect with the USB cable or over Wi-Fi/Connect over Wi-Fi (the USB cable does not work here)/; s/Menu button: NexoVR menu\. Hold it: recenter/View (left): FrameFive menu. Hold it: recenter/; s/"Both thumbsticks together: Options"/"Menu (right): Options.  X and Y: Square and Triangle"/; s/"Tap the menu button"/"Tap View (left)"/; s/"Hold the menu button"/"Hold View (left)"/; s/"Press both thumbsticks"/"Menu (right)"/; s/"Quest battery low"/"Steam Frame battery low"/; s/"QUEST %s"/"FRAME %s"/; s/needs a Quest 3"/is not available"/; s/(resolucao de Quest 3 liberada)/(full resolution)/; s/NexoVR report/FrameFive report (based on NexoVR)/' "$B/src/menu.c" "$B/src/video.c" "$B/src/principal.c"
NOME="${MARCA:-FrameFive}"; MIN="${NOME,,}"   # both can be given another value
RAIZ="$(cd "$A/../.." && pwd)"; SEM=("-ffile-prefix-map=$RAIZ=." "-ffile-prefix-map=${OXR_SDK:-/nada}=openxr-sdk")   # no folders of whoever builds it in the program
INC=(-I"$A/compat" -I"$A/src" -I"$B/src" -I"$A/terceiros" -I"$Q/terceiros/openxr/include")
[ "$ALVO" = arm64 ] && { mkdir -p "$B/inc"; for d in EGL GLES2 GLES3 KHR; do ln -sfn "/usr/include/$d" "$B/inc/$d"; done; INC+=(-I"$B/inc"); }
F=("${SEM[@]}" -std=gnu11 -O2 -g1 -pthread -D_GNU_SOURCE -DEGL_NO_X11 -DMESA_EGL_NO_X11_HEADERS -include "$A/compat/frame_base.h" -Wall -Wextra -Wno-missing-field-initializers -Wno-format-truncation -Wno-unused-parameter)
sed -i -E "/^#include|getenv|MARCA_MIN/! s/FrameFive/$NOME/g" "$B"/src/*.[ch]   # and in the texts
[ -n "${MARCA:-}" ] && F+=("-DMARCA=\"$NOME\"" "-DMARCA_MIN=\"$MIN\"")
[ -n "${VERSAO:-}" ] && F+=("-DFRAMEBRUG_VERSAO=\"$VERSAO\"")
L=()
[ "$ALVO" = x64-test ] && { F+=(-DFRAME_FFMPEG); L+=(-lavcodec -lavutil); [ -n "${SAN:-}" ] && { F+=(-fsanitize="$SAN"); L+=(-fsanitize="$SAN"); }; }
O=()
for c in "$B"/src/*.c "$A"/src/*.c; do o="$B/obj/$(basename "$(dirname "$c")")_$(basename "$c" .c)_$( [ "${c#"$A/src/"}" != "$c" ] && echo f || echo q).o"; "$CC" "${F[@]}" "${INC[@]}" -c "$c" -o "$o"; O+=("$o"); done
# the OpenXR loader (Khronos, Apache-2.0), in the program itself
S="$OXR_SDK/src"
if [ ! -f "$B/lib/liboxr.a" ]; then
  mkdir -p "$B/oxr"; touch "$B/oxr/loader_build_config.h"
  for c in "$S"/loader/{api_layer_interface,loader_core,loader_instance,loader_logger,loader_logger_recorders,manifest_file,runtime_interface,loader_init_data,loader_properties}.cpp "$S"/common/{object_info,filesystem_utils}.cpp "$S"/{xr_generated_dispatch_table_core,xr_generated_dispatch_table}.c* "$S"/loader/xr_generated_loader.cpp "$S"/external/jsoncpp/src/lib_json/*.cpp; do
    [ -f "$c" ] || continue
    x="$CXX -std=c++17"; case "$c" in *.c) x="$CC";; esac
    $x "${SEM[@]}" -O2 -DXR_OS_LINUX -DXRAPI_ATTR= -UXRAPI_ATTR -DXR_USE_PLATFORM_EGL -DXR_USE_GRAPHICS_API_OPENGL -DHAVE_SECURE_GETENV -DSYSCONFDIR='"/etc"' -DFALLBACK_CONFIG_DIRS='"/etc/xdg"' -DFALLBACK_DATA_DIRS='"/usr/local/share:/usr/share"' \
      -DJSON_USE_EXCEPTION=1 -I"$S" -I"$S/common" -I"$S/loader" -I"$OXR_SDK/include" -I"$S/external/jsoncpp/include" "${INC[@]: -1}" -I"$B/oxr" -c "$c" -o "$B/oxr/$(basename "$c").o"
  done
  "${P}ar" rcs "$B/lib/liboxr.a" "$B"/oxr/*.o
fi
if [ "$ALVO" = arm64 ]; then   # EGL and OpenGL come with SteamOS; to link, only their names are needed
  "${P}nm" -u "${O[@]}" | awk '{print $2}' | sort -u > "$B/faltam"
  for par in "EGL.so.1 ^egl[A-Z]" "OpenGL.so.0 ^gl[A-Z]"; do set -- $par; n="${1%%.*}"
    grep -E "$2" "$B/faltam" | sed 's/.*/void &(void){}/' > "$B/lib/$n.c"; "$CC" -shared -fPIC -fno-builtin -Wl,-soname,"lib$1" -o "$B/lib/lib$n.so" "$B/lib/$n.c"; done
fi
"$CXX" -pthread -o "$B/$MIN" "${O[@]}" "$B/lib/liboxr.a" -L"$B/lib" "${L[@]}" -lEGL -lOpenGL -ldl -lm -static-libstdc++ -static-libgcc -Wl,-z,relro,-z,now
cp -r "$A/merk/steam" "$B/"; cp "$A"/fontes/*.ttf "$B/"; cp "${NEXO_ELF:?}" "$B/framefive-ps5.elf"
V="$(grep 'define APP_VERSAO' "$Q/src/comum.h" | cut -d'"' -f2)"; grep -qaF "(NexoVR $V)" "$B/framefive-ps5.elf" || { echo "the PS5 program is not version $V"; exit 1; }
echo "ok: $B/$MIN"
