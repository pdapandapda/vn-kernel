#!/usr/bin/env bash
# 从 GitHub 拉取上游内核更新并合并进本仓库（git subtree）。
#
# 用法:
#   scripts/sync_upstream.sh                 # 依次同步全部四个通道
#   scripts/sync_upstream.sh lune advhd      # 只同步指定通道
#
# 通道与远端（git remote -v）:
#   lune      kernels/lune       ← lune     main        pdapandapda/lune-emu
#   advhd     kernels/advhd      ← advhd    main        pdapandapda/advhd-emu
#   krkr      kernels/krkr       ← krkr     main        pdapandapda/krkrsdl3_build_nx
#   krkr-src  kernels/krkr/cpp   ← krkr-src nx-vulkan   pdapandapda/krkrsdl3
#
# 合并冲突按普通 git merge 处理：解决后 git add <文件> && git commit。
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

sync_one() {
    case "$1" in
        lune)
            git subtree pull --prefix=kernels/lune lune main \
                -m "Sync upstream lune-emu main" ;;
        advhd)
            git subtree pull --prefix=kernels/advhd advhd main \
                -m "Sync upstream advhd-emu main" ;;
        krkr)
            git subtree pull --prefix=kernels/krkr krkr main \
                -m "Sync upstream krkrsdl3_build_nx main" ;;
        krkr-src)
            git subtree pull --prefix=kernels/krkr/cpp krkr-src nx-vulkan \
                -m "Sync upstream krkrsdl3 nx-vulkan" ;;
        *)
            echo "未知通道: $1（可选: lune | advhd | krkr | krkr-src）" >&2
            return 2 ;;
    esac
}

targets=("$@")
if [ "${#targets[@]}" -eq 0 ]; then
    targets=(lune advhd krkr krkr-src)
fi

for t in "${targets[@]}"; do
    echo "=== [$t] git subtree pull ==="
    sync_one "$t"
done
echo "全部同步完成。"
