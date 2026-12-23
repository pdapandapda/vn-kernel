#!/usr/bin/env bash
# 用系统依赖构建 krkrsdl3（Vulkan + OpenGL/GLES3/GLES2 + 软件渲染；不依赖 vcpkg / glad）
#
# 用法:
#   scripts/build_krkr.sh           # 默认 shared：合并仓库用的内核动态库
#   scripts/build_krkr.sh exe       # 独立可执行文件（不经过 vnrun，可直接运行）
#   scripts/build_krkr.sh both      # 两者都建
#
# 产物:
#   shared -> kernels/krkr/build-linux/libkrkr_kernel.so
#   exe    -> kernels/krkr/build-linux-exe/krkrsdl3（同目录自动带 Res/）
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
KRKR="$ROOT/kernels/krkr"
PLUTO="$KRKR/third_party/plutovg"
PREFIX="$PLUTO/prefix"

"$ROOT/scripts/ensure_krkr_cubism.sh"
MODE="${1:-shared}"
if [ "$MODE" = "both" ]; then
    "$0" shared
    "$0" exe
    exit 0
fi
case "$MODE" in
    shared)
        BUILD="$KRKR/build-linux"
        SHARED_FLAG="-DBUILD_SHARED_KERNEL=ON"
        OUT="$BUILD/libkrkr_kernel.so"
        ;;
    exe)
        BUILD="$KRKR/build-linux-exe"
        SHARED_FLAG="-DBUILD_SHARED_KERNEL=OFF"
        OUT="$BUILD/krkrsdl3"
        ;;
    *)
        echo "用法: $0 [shared|exe|both]" >&2
        exit 2
        ;;
esac

# 1) plutovg（系统未安装，体积很小，静态库）
if [ ! -f "$PREFIX/lib/libplutovg.a" ]; then
    echo "[krkr] building plutovg ..."
    cmake -S "$PLUTO" -B "$PLUTO/build" -DCMAKE_BUILD_TYPE=Release \
          -DBUILD_SHARED_LIBS=OFF -DCMAKE_INSTALL_PREFIX="$PREFIX" >/dev/null
    cmake --build "$PLUTO/build" -j"$(nproc)" >/dev/null
    cmake --install "$PLUTO/build" >/dev/null
fi

# 2) krkrsdl3
# 注意：/usr/local/lib/libfreetype.a 是非 PIC 静态库，不能链进共享库；
# 这里强制使用发行版共享库 libfreetype.so（/usr/lib/aarch64-linux-gnu）。
cmake -S "$KRKR" -B "$BUILD" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DLINUX=ON \
    "$SHARED_FLAG" \
    -DUSE_FFMPEG=ON \
    -DUSE_RENDER_GL=ON \
    -DUSE_RENDER_VK=ON \
    -DFREETYPE_LIBRARY=/usr/lib/aarch64-linux-gnu/libfreetype.so \
    -DFREETYPE_LIBRARY_RELEASE=/usr/lib/aarch64-linux-gnu/libfreetype.so \
    -DFREETYPE_INCLUDE_DIR_freetype2=/usr/include/freetype2 \
    -DFREETYPE_INCLUDE_DIR_ft2build=/usr/include/freetype2 \
    -DCMAKE_PREFIX_PATH="$KRKR/cmake/compat;$PREFIX" \
    -DCMAKE_MODULE_PATH="$KRKR/cmake/compat"

cmake --build "$BUILD" -j"$(nproc)"
echo "[krkr] built: $OUT"
