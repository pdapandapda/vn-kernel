#!/usr/bin/env bash
# 构建 Siglus 内核（siglus_rs 的 siglus_engine）并封装成 vnrun 可加载的动态库。
#
# 用法:
#   scripts/build_siglus.sh            # 构建 siglus_engine release + build/lib/libsiglus_kernel.so
#   scripts/build_siglus.sh exe        # 只构建独立可执行文件（不经过 vnrun）
#
# 产物:
#   kernels/siglus/target/release/siglus_engine   （或 $CARGO_TARGET_DIR/release/siglus_engine）
#   build/lib/siglus_engine + build/lib/libsiglus_kernel.so （默认模式）
#
# 环境变量:
#   CARGO_TARGET_DIR  可指向已有 target 目录复用依赖缓存（默认 kernels/siglus/target）
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
DIR="$ROOT/kernels/siglus"
LIBDIR="$ROOT/build/lib"
MODE="${1:-shared}"

if [ "$MODE" != "shared" ] && [ "$MODE" != "exe" ]; then
    echo "用法: $0 [shared|exe]" >&2
    exit 2
fi

export CARGO_TARGET_DIR="${CARGO_TARGET_DIR:-$DIR/target}"
echo "[siglus] cargo build --release -p siglus_scene_vm --bin siglus_engine (target: $CARGO_TARGET_DIR)"
cargo build --manifest-path "$DIR/Cargo.toml" --release --locked \
    -p siglus_scene_vm --bin siglus_engine

BIN_ORIG="$CARGO_TARGET_DIR/release/siglus_engine"
if [ ! -x "$BIN_ORIG" ]; then
    echo "[siglus] missing build output: $BIN_ORIG" >&2
    exit 1
fi
if [ "$MODE" = "exe" ]; then
    echo "[siglus] built: $BIN_ORIG"
    exit 0
fi

mkdir -p "$LIBDIR"
install -m 755 "$BIN_ORIG" "$LIBDIR/siglus_engine"
gcc -O2 -Wall -Wextra -fPIC -shared -I"$ROOT/include" \
    -DVN_KERNEL_ID='"siglus"' \
    -DVN_KERNEL_NAME='"Siglus (siglus_rs)"' \
    -DVN_KERNEL_DESC='"SiglusEngine / RealLive / AVG32 / UK2  [siglus_rs]"' \
    -DVN_KERNEL_BIN='"siglus_engine"' \
    -o "$LIBDIR/libsiglus_kernel.so" "$ROOT/wrappers/exec_kernel.c" -ldl
echo "[siglus] built: $LIBDIR/libsiglus_kernel.so + siglus_engine"
