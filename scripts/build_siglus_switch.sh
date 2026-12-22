#!/usr/bin/env bash
# 构建 Switch 版 siglus 内核 NRO（platform/switch 已有完整移植）。
# 产物: build/switch/kernels/siglus.nro
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
DIR="$ROOT/kernels/siglus/platform/switch"
OUT="$ROOT/build/switch/kernels"
export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"

mkdir -p "$OUT"
bash "$DIR/build_switch.sh" "$@"
cp -f "$DIR/runtime/siglus_switch.nro" "$OUT/siglus.nro"
echo "[siglus-switch] built: $OUT/siglus.nro"
