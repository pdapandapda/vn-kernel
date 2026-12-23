#!/usr/bin/env bash
# 构建 Switch 版 artemis 内核 NRO（SDL3 GLES2 host + GLFW 兼容层）。
# 产物: build/switch/kernels/artemis.nro
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
DIR="$ROOT/kernels/artemis"
OUT="$ROOT/build/switch/kernels"
BUILD="$DIR/build-switch"
export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
PORTLIBS="$DEVKITPRO/portlibs/switch"
PC="$PORTLIBS/bin/aarch64-none-elf-pkg-config"
CC="$DEVKITPRO/devkitA64/bin/aarch64-none-elf-gcc"
CXX="$DEVKITPRO/devkitA64/bin/aarch64-none-elf-g++"

mkdir -p "$BUILD/obj" "$BUILD/lua" "$OUT"
BASE="-O2 -D__SWITCH__ -DARTC_AUDIO_SDL3 -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE -I$DEVKITPRO/libnx/include"
CXXF="-std=gnu++17 $BASE -DARTC_HAS_GLES=1 -I$DIR/src -I$DIR/src/render -I$DIR/third_party -I$DIR/third_party/lua-5.1.5/src -I$DIR/platform/switch/glfw_shim -I$PORTLIBS/include"
PCFLAGS=$(PKG_CONFIG_LIBDIR=$PORTLIBS/lib/pkgconfig $PC --cflags sdl3)
LIBS=$(PKG_CONFIG_LIBDIR=$PORTLIBS/lib/pkgconfig $PC --libs sdl3 | sed 's,-lEGL -lglapi -ldrm_nouveau,,g')
LIBS="$LIBS -lvulkan -lzstd -lexpat"

for f in "$DIR"/third_party/lua-5.1.5/src/*.c; do
    case "$(basename "$f")" in lua.c|luac.c) continue;; esac
    "$CC" $BASE -I"$DIR/third_party/lua-5.1.5/src" -c "$f" -o "$BUILD/lua/$(basename "${f%.c}").o"
done
"$CC" $BASE -I"$DIR/platform/switch/glfw_shim" $PCFLAGS -c "$DIR/platform/switch/glfw_shim/glfw_shim.c" -o "$BUILD/glfw_shim.o"
"$CC" $BASE -c "$DIR/platform/switch/posix_shim.c" -o "$BUILD/posix_shim.o"

for f in $(find "$DIR/src/pack" "$DIR/src/config" "$DIR/src/script" "$DIR/src/log" \
        "$DIR/src/render" "$DIR/src/audio" "$DIR/src/save" "$DIR/src/input" \
        "$DIR/src/core" "$DIR/src/util" -name '*.cpp'); do
    rel="${f#$DIR/}"
    "$CXX" $CXXF -c "$f" -o "$BUILD/obj/$(echo "$rel" | tr '/' '_').o"
done
"$CXX" $CXXF $PCFLAGS -c "$DIR/src/host/linux_main.cpp" -o "$BUILD/linux_main.o"

"$CXX" -specs=$DEVKITPRO/libnx/switch.specs -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE \
    -Wl,--gc-sections -L$PORTLIBS/lib -L$DEVKITPRO/libnx/lib \
    "$BUILD"/obj/*.o "$BUILD"/lua/*.o "$BUILD"/glfw_shim.o "$BUILD"/posix_shim.o "$BUILD"/linux_main.o \
    $LIBS -lz -lGLESv2 -lEGL -lglapi -ldrm_nouveau -lnx -lm -lpthread \
    -o "$BUILD/artemis.elf"

NACP="$BUILD/artemis.nacp"
ROMFS="$BUILD/romfs"
"$DEVKITPRO/tools/bin/nacptool" --create "artemis (Switch)" "pdapanda" "0.1.0" "$NACP" --titleid=0100A11C5EEE0006 >/dev/null
mkdir -p "$ROMFS"
cp -f "$ROOT/kernels/krkr/Res/DroidSansFallback.ttf" "$ROMFS/"
cp -f "$ROOT/kernels/krkr/Res/default.cur" "$ROMFS/"
"$DEVKITPRO/tools/bin/elf2nro" "$BUILD/artemis.elf" "$OUT/artemis.nro" \
    --nacp="$NACP" --icon="$ROOT/kernels/krkr/icon_nx.jpg" --romfsdir="$ROMFS"
echo "[artemis-switch] built: $OUT/artemis.nro"
