#!/usr/bin/env bash
# 构建 Switch 版 advhd 内核 NRO（chainload 启动，兼容 vnrun）。
# 产物: build/switch/kernels/advhd.nro
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
DIR="$ROOT/kernels/advhd"
OUT="$ROOT/build/switch/kernels"
BUILD="$DIR/build-switch"
export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
PORTLIBS="$DEVKITPRO/portlibs/switch"
PC="$PORTLIBS/bin/aarch64-none-elf-pkg-config"
CC="$DEVKITPRO/devkitA64/bin/aarch64-none-elf-gcc"
CXX="$DEVKITPRO/devkitA64/bin/aarch64-none-elf-g++"

mkdir -p "$BUILD/obj" "$BUILD/lua" "$OUT"
BASE="-O2 -D__SWITCH__ -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE -I$DEVKITPRO/libnx/include -I$DIR/src"
PCFLAGS=$(PKG_CONFIG_LIBDIR=$PORTLIBS/lib/pkgconfig $PC --cflags sdl3 sdl3-image sdl3-ttf vorbisfile libavformat libavcodec libavutil libswscale libswresample libpng)
LIBS=$(PKG_CONFIG_LIBDIR=$PORTLIBS/lib/pkgconfig $PC --libs sdl3 sdl3-image sdl3-ttf vorbisfile libavformat libavcodec libavutil libswscale libswresample libpng \
    | sed 's,-lEGL -lglapi -ldrm_nouveau,,g')
LIBS="$LIBS -lvulkan -lzstd -lexpat"

LUA="$DIR/third_party/lua-5.3.6/src"
for f in "$LUA"/*.c; do
    case "$(basename "$f")" in lua.c|luac.c|onelua.c|ltests.c) continue;; esac
    "$CC" $BASE -DLLONG_MAX=__LONG_LONG_MAX__ -I"$LUA" -c "$f" -o "$BUILD/lua/$(basename "${f%.c}").o"
done

SRC="src/core/util.cpp src/core/arc.cpp src/core/ws2.cpp src/core/pna.cpp src/core/vm.cpp src/platform/config.cpp src/platform/audio.cpp src/platform/nativesave.cpp src/platform/movie.cpp src/platform/luaui.cpp src/platform/main.cpp src/platform/iconv_switch.c"
for f in $SRC; do
    "$CXX" -std=gnu++17 $BASE -DLLONG_MAX=__LONG_LONG_MAX__ -DSDL_DISABLE_OLD_NAMES=1 \
        -I"$LUA" $PCFLAGS -c "$DIR/$f" -o "$BUILD/obj/$(basename "${f%.*}").o"
done

"$CXX" -specs=$DEVKITPRO/libnx/switch.specs -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE \
    -Wl,--gc-sections -L$PORTLIBS/lib -L$DEVKITPRO/libnx/lib \
    "$BUILD"/obj/*.o "$BUILD"/lua/*.o $LIBS -lEGL -lglapi -ldrm_nouveau -lnx -lm \
    -o "$BUILD/advhd.elf"

NACP="$BUILD/advhd.nacp"
ROMFS="$BUILD/romfs"
"$DEVKITPRO/tools/bin/nacptool" --create "advhd (Switch)" "pdapanda" "0.1.0" "$NACP" --titleid=0100A11C5EEE0003 >/dev/null
mkdir -p "$ROMFS"
cp -f "$ROOT/kernels/krkr/Res/DroidSansFallback.ttf" "$ROMFS/"
cp -f "$ROOT/kernels/krkr/Res/default.cur" "$ROMFS/"
"$DEVKITPRO/tools/bin/elf2nro" "$BUILD/advhd.elf" "$OUT/advhd.nro" \
    --nacp="$NACP" --icon="$ROOT/kernels/krkr/icon_nx.jpg" --romfsdir="$ROMFS"
echo "[advhd-switch] built: $OUT/advhd.nro"
