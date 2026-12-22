#!/usr/bin/env bash
# 构建 Switch 版统一前端 vnrun（launcher NRO）。
# 产物: frontend/switch/vnrun_switch.nro，并复制到 build/switch/。
# 需要: devkitPro (devkitA64 + libnx + switch-tools) 以及 SDL3-Switch portlibs:
#   /opt/devkitpro/portlibs/switch/{SDL3,SDL3_ttf,...}
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
OUT="$ROOT/build/switch"

make -C "$ROOT/frontend/switch" "$@"
mkdir -p "$OUT"
cp -f "$ROOT/frontend/switch/vnrun_switch.nro" "$OUT/"
echo "[vnrun-switch] built: $OUT/vnrun_switch.nro"
