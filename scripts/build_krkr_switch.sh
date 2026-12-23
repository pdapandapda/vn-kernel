#!/usr/bin/env bash
# 构建 Switch 版 krkr 内核 NRO（已在 krkrsdl3_build_nx 中支持）。
# 产物: build/switch/kernels/krkr.nro
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
DIR="$ROOT/kernels/krkr"
BUILD="$DIR/build-switch"
OUT="$ROOT/build/switch/kernels"
"$ROOT/scripts/ensure_krkr_cubism.sh"
export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"

mkdir -p "$OUT"
# 全部依赖均来自 /opt/devkitpro/portlibs/switch（含自编 SDL3 / mesa-switch /
# plutovg 与占位 glad，见 frontend/switch/README.md）。
cmake -S "$DIR" -B "$BUILD" \
    -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" \
    -DCMAKE_BUILD_TYPE=Release \
    -DNINTENDO_SWITCH=ON \
    -DUSE_RENDER_GL=ON \
    -DUSE_RENDER_VK=ON \
    -DCMAKE_CXX_FLAGS="-I$DEVKITPRO/portlibs/switch/include" \
    -DCMAKE_C_FLAGS="-I$DEVKITPRO/portlibs/switch/include -DSQLITE_OMIT_WAL" \
    -DCMAKE_EXE_LINKER_FLAGS="-specs=$DEVKITPRO/libnx/switch.specs -fPIE -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -L$DEVKITPRO/portlibs/switch/lib -L$DEVKITPRO/libnx/lib"
cmake --build "$BUILD" -j"$(nproc)"
cp -f "$BUILD/krkrsdl3.nro" "$OUT/krkr.nro"
echo "[krkr-switch] built: $OUT/krkr.nro"
