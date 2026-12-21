#!/usr/bin/env bash
# 构建 Artemis 内核（artemis-compat 的 Linux 原生宿主 artemis-linux）并封装成
# vnrun 可加载的动态库。
#
# 用法:
#   scripts/build_artemis.sh            # 构建 artemis-linux + build/lib/libartemis_kernel.so
#   scripts/build_artemis.sh exe        # 只构建独立可执行文件（不经过 vnrun）
#
# 依赖（与上游 README 一致）: pkg-config + glfw3 + egl + glesv2（ALSA 可选）。
#
# 产物:
#   kernels/artemis/build/artemis-linux
#   build/lib/artemis-linux + build/lib/libartemis_kernel.so （默认模式）
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
DIR="$ROOT/kernels/artemis"
BUILD="$DIR/build"
LIBDIR="$ROOT/build/lib"
MODE="${1:-shared}"

if [ "$MODE" != "shared" ] && [ "$MODE" != "exe" ]; then
    echo "用法: $0 [shared|exe]" >&2
    exit 2
fi

cmake -S "$DIR" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$BUILD" --target artemis-linux -j"$(nproc)"

BIN_ORIG="$BUILD/artemis-linux"
if [ ! -x "$BIN_ORIG" ]; then
    echo "[artemis] missing build output: $BIN_ORIG" >&2
    exit 1
fi
if [ "$MODE" = "exe" ]; then
    echo "[artemis] built: $BIN_ORIG"
    exit 0
fi

mkdir -p "$LIBDIR"
install -m 755 "$BIN_ORIG" "$LIBDIR/artemis-linux"
gcc -O2 -Wall -Wextra -fPIC -shared -I"$ROOT/include" \
    -DVN_KERNEL_ID='"artemis"' \
    -DVN_KERNEL_NAME='"Artemis (artemis-compat)"' \
    -DVN_KERNEL_DESC='"Artemis Engine .pfs runtime  [artemis-compat]"' \
    -DVN_KERNEL_BIN='"artemis-linux"' \
    -o "$LIBDIR/libartemis_kernel.so" "$ROOT/wrappers/exec_kernel.c" -ldl
echo "[artemis] built: $LIBDIR/libartemis_kernel.so + artemis-linux"
