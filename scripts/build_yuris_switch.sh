#!/usr/bin/env bash
# 构建 Switch 版 YU-RIS（yuris-kernel / yu-cli）内核 NRO。
# 产物: build/switch/kernels/yuris.nro
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
mkdir -p "$ROOT/build/switch/kernels"
bash "$ROOT/kernels/yuris/tools/switch/build.sh" "${1:-fast}"
echo "[yuris-switch] built: $ROOT/build/switch/kernels/yuris.nro"
