#!/usr/bin/env bash
# 构建 YU-RIS 内核（yuris-kernel 的 yu-cli）并封装成 vnrun 可加载的动态库。
#
# 用法:
#   scripts/build_yuris.sh            # 构建 yu-cli release + build/lib/libyuris_kernel.so
#   scripts/build_yuris.sh exe        # 只构建独立可执行文件（不经过 vnrun）
#
# 产物:
#   kernels/yuris/target/release/yu-cli        （或 $CARGO_TARGET_DIR/release/yu-cli）
#   build/lib/yu-cli + build/lib/libyuris_kernel.so （默认模式）
#
# 环境变量:
#   CARGO_TARGET_DIR  可指向已有 target 目录复用依赖缓存（默认 kernels/yuris/target）
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
DIR="$ROOT/kernels/yuris"
LIBDIR="$ROOT/build/lib"
MODE="${1:-shared}"

if [ "$MODE" != "shared" ] && [ "$MODE" != "exe" ]; then
    echo "用法: $0 [shared|exe]" >&2
    exit 2
fi

export CARGO_TARGET_DIR="${CARGO_TARGET_DIR:-$DIR/target}"
echo "[yuris] cargo build --release -p yu-cli (target: $CARGO_TARGET_DIR)"
cargo build --manifest-path "$DIR/Cargo.toml" --release --locked -p yu-cli

BIN_ORIG="$CARGO_TARGET_DIR/release/yu-cli"
if [ ! -x "$BIN_ORIG" ]; then
    echo "[yuris] missing build output: $BIN_ORIG" >&2
    exit 1
fi
if [ "$MODE" = "exe" ]; then
    echo "[yuris] built: $BIN_ORIG"
    exit 0
fi

mkdir -p "$LIBDIR"
install -m 755 "$BIN_ORIG" "$LIBDIR/yu-cli"
gcc -O2 -Wall -Wextra -fPIC -shared -I"$ROOT/include" \
    -DVN_KERNEL_ID='"yuris"' \
    -DVN_KERNEL_NAME='"YU-RIS (yuris-kernel)"' \
    -DVN_KERNEL_DESC='"YU-RIS .ypf script engine  [yuris-kernel]"' \
    -DVN_KERNEL_BIN='"yu-cli"' \
    -o "$LIBDIR/libyuris_kernel.so" "$ROOT/wrappers/exec_kernel.c" -ldl
echo "[yuris] built: $LIBDIR/libyuris_kernel.so + yu-cli"
