#!/usr/bin/env bash
# 用系统依赖构建 krkrsdl3 内核动态库（libkrkr_kernel.so）
# 产出: kernels/krkr/build-linux/libkrkr_kernel.so
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
KRKR="$ROOT/kernels/krkr"
PLUTO="$KRKR/third_party/plutovg"
PREFIX="$PLUTO/prefix"
BUILD="$KRKR/build-linux"

# 1) plutovg（系统未安装，体积很小，静态库）
if [ ! -f "$PREFIX/lib/libplutovg.a" ]; then
    echo "[krkr] building plutovg ..."
    cmake -S "$PLUTO" -B "$PLUTO/build" -DCMAKE_BUILD_TYPE=Release \
          -DBUILD_SHARED_LIBS=OFF -DCMAKE_INSTALL_PREFIX="$PREFIX" >/dev/null
    cmake --build "$PLUTO/build" -j"$(nproc)" >/dev/null
    cmake --install "$PLUTO/build" >/dev/null
fi

# 2) krkrsdl3（Vulkan + 软件渲染；不依赖 glad/OpenGL 后端）
# 注意：/usr/local/lib/libfreetype.a 是非 PIC 静态库，不能链进共享库；
# 这里强制使用发行版共享库 libfreetype.so（/usr/lib/aarch64-linux-gnu）。
cmake -S "$KRKR" -B "$BUILD" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DLINUX=ON \
    -DBUILD_SHARED_KERNEL=ON \
    -DUSE_FFMPEG=ON \
    -DUSE_RENDER_GL=OFF \
    -DUSE_RENDER_VK=ON \
    -DFREETYPE_LIBRARY=/usr/lib/aarch64-linux-gnu/libfreetype.so \
    -DFREETYPE_LIBRARY_RELEASE=/usr/lib/aarch64-linux-gnu/libfreetype.so \
    -DFREETYPE_INCLUDE_DIR_freetype2=/usr/include/freetype2 \
    -DFREETYPE_INCLUDE_DIR_ft2build=/usr/include/freetype2 \
    -DCMAKE_PREFIX_PATH="$KRKR/cmake/compat;$PREFIX" \
    -DCMAKE_MODULE_PATH="$KRKR/cmake/compat"

cmake --build "$BUILD" -j"$(nproc)"
echo "[krkr] built: $BUILD/libkrkr_kernel.so"
