#!/usr/bin/env bash
# Build YU-RIS (yuris-kernel) Nintendo Switch NRO.
#   tools/switch/build.sh [fast|release] [--no-rust]
# Output: build/switch/kernels/yuris.nro (root scripts/build_yuris_switch.sh wraps it)
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../../.." && pwd)"
YDIR="$(cd "$HERE/../.." && pwd)"
OUT="${YU_SWITCH_OUT:-$ROOT/build/switch/kernels}"
PROFILE="${1:-fast}"
NO_RUST=0
for a in "$@"; do [ "$a" = "--no-rust" ] && NO_RUST=1; done

export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
export DEVKITA64="$DEVKITPRO/devkitA64"
PORTLIBS="$DEVKITPRO/portlibs/switch"
PC="$PORTLIBS/bin/aarch64-none-elf-pkg-config"
CC="$DEVKITA64/bin/aarch64-none-elf-gcc"
CXX="$DEVKITA64/bin/aarch64-none-elf-g++"
ELF2NRO="$DEVKITPRO/tools/bin/elf2nro"
NACPTOOL="$DEVKITPRO/tools/bin/nacptool"
RUSTUP_TOOLCHAIN="${RUSTUP_TOOLCHAIN:-nightly-2026-01-20}"
TARGET_JSON="$HERE/aarch64-switch.json"
TARGET_DIR="${YU_SWITCH_TARGET_DIR:-$ROOT/kernels/yuris/target-switch}"
RUST_PROFILE="$PROFILE"

B="$HERE/runtime/build"
mkdir -p "$B" "$OUT" "$B/romfs"

if [ "$NO_RUST" = 0 ]; then
    echo "[yuris-switch] cargo build yu-host-switch ($RUST_PROFILE)"
    ( cd "$YDIR" && CARGO_TARGET_DIR="$TARGET_DIR" DEVKITPRO="$DEVKITPRO" \
        rustup run "$RUSTUP_TOOLCHAIN" cargo build \
        --config 'patch.crates-io.libc.path="tools/switch/patches/libc-0.2.191"' \
        -p yu-host-switch --lib --profile "$RUST_PROFILE" \
        --target "$TARGET_JSON" -Zbuild-std=std,panic_abort )
fi
# custom target dir name derived from json file stem
RUST_LIB="$TARGET_DIR/aarch64-switch/$RUST_PROFILE/libyu_host_switch.a"
if [ ! -f "$RUST_LIB" ]; then
    echo "[yuris-switch] Rust staticlib not found: $RUST_LIB" >&2
    exit 1
fi

CFLAGS="-O2 -D__SWITCH__ -Wall -Wextra -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE -I$DEVKITPRO/libnx/include -I$HERE/runtime"
CFLAGS+=" $(PKG_CONFIG_LIBDIR=$PORTLIBS/lib/pkgconfig $PC --cflags sdl3)"
SDL_LIBS=$(PKG_CONFIG_LIBDIR=$PORTLIBS/lib/pkgconfig $PC --libs sdl3 | sed 's,-lEGL -lglapi -ldrm_nouveau,,g')

"$CC" $CFLAGS -c "$HERE/runtime/main.c" -o "$B/main.o"
"$CC" $CFLAGS -c "$HERE/runtime/libc_shim.c" -o "$B/libc_shim.o"

LDFLAGS="-specs=$DEVKITPRO/libnx/switch.specs -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE"
"$CXX" $LDFLAGS \
    -Wl,--gc-sections -Wl,--allow-multiple-definition \
    -Wl,--wrap=stat -Wl,--wrap=lstat -Wl,--wrap=fstat -Wl,--wrap=readdir_r \
    -L"$PORTLIBS/lib" -L"$DEVKITPRO/libnx/lib" \
    "$B/main.o" "$B/libc_shim.o" "$RUST_LIB" \
    -Wl,--start-group $SDL_LIBS -lEGL -lglapi -ldrm_nouveau -lvulkan -lzstd -lexpat -lstdc++ -lnx -lm -Wl,--end-group \
    -o "$B/yuris_switch.elf"

NACP="$B/yuris.nacp"
"$NACPTOOL" --create "YU-RIS (Switch)" "pdapanda" "0.1.0" "$NACP" --titleid=0100A11C5EEE0005 >/dev/null
cp -f "$ROOT/kernels/krkr/Res/DroidSansFallback.ttf" "$B/romfs/" 2>/dev/null || true
# 虚拟光标素材与 krkr 一致:同一份 Res/default.cur
cp -f "$ROOT/kernels/krkr/Res/default.cur" "$B/romfs/default.cur"
"$ELF2NRO" "$B/yuris_switch.elf" "$OUT/yuris.nro" \
    --nacp="$NACP" --icon="$ROOT/kernels/krkr/icon_nx.jpg" --romfsdir="$B/romfs"
ls -lh "$OUT/yuris.nro"
