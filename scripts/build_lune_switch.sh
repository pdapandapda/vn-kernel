#!/usr/bin/env bash
# 构建 Switch 版 lune 内核 NRO（chainload 启动，兼容 vnrun）。
# 产物: build/switch/kernels/lune.nro
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
DIR="$ROOT/kernels/lune/sdl3"
OUT="$ROOT/build/switch/kernels"
BUILD="$DIR/build-switch"
export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
PORTLIBS="$DEVKITPRO/portlibs/switch"
PC="$PORTLIBS/bin/aarch64-none-elf-pkg-config"
CC="$DEVKITPRO/devkitA64/bin/aarch64-none-elf-gcc"
CXX="$DEVKITPRO/devkitA64/bin/aarch64-none-elf-g++"

mkdir -p "$BUILD" "$OUT"
CFLAGS="-O2 -D__SWITCH__ -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE -I$DEVKITPRO/libnx/include"
CFLAGS+=" $(PKG_CONFIG_LIBDIR=$PORTLIBS/lib/pkgconfig $PC --cflags sdl3 sdl3-ttf vorbisfile libavformat libavcodec libswscale libswresample libavutil)"
LIBS=$(PKG_CONFIG_LIBDIR=$PORTLIBS/lib/pkgconfig $PC --libs sdl3 sdl3-ttf vorbisfile libavformat libavcodec libswscale libswresample libavutil \
    | sed 's,-lEGL -lglapi -ldrm_nouveau,,g')
LIBS="$LIBS -lvulkan -lzstd -lexpat"

SRC="main.c engine.c grpimg.c ui_assets.c cfg.c audio.c debug.c patch.c movie.c iconv_switch.c"
for f in $SRC; do
    "$CC" $CFLAGS -c "$DIR/$f" -o "$BUILD/${f%.c}.o"
done

"$CXX" -specs=$DEVKITPRO/libnx/switch.specs -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE \
    -Wl,--gc-sections -L$PORTLIBS/lib -L$DEVKITPRO/libnx/lib \
    "$BUILD"/*.o $LIBS -lEGL -lglapi -ldrm_nouveau -lnx -lm \
    -o "$BUILD/lune.elf"

NACP="$BUILD/lune.nacp"
ROMFS="$BUILD/romfs"
"$DEVKITPRO/tools/bin/nacptool" --create "lune (Switch)" "pdapanda" "0.1.0" "$NACP" --titleid=0100A11C5EEE0002 >/dev/null
mkdir -p "$ROMFS"
cp -f "$ROOT/kernels/krkr/Res/DroidSansFallback.ttf" "$ROMFS/"
cp -f "$ROOT/kernels/krkr/Res/default.cur" "$ROMFS/"
"$DEVKITPRO/tools/bin/elf2nro" "$BUILD/lune.elf" "$OUT/lune.nro" \
    --nacp="$NACP" --icon="$ROOT/kernels/krkr/icon_nx.jpg" --romfsdir="$ROMFS"
echo "[lune-switch] built: $OUT/lune.nro"
