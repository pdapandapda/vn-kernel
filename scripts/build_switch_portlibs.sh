#!/usr/bin/env bash
# 从源码构建并安装 Switch 所需的自编 portlibs 到 /opt/devkitpro/portlibs/switch。
#
# 先决条件：
#   1. devkitPro switch-dev + dkp-pacman 官方 portlibs（见 frontend/switch/README.md）
#   2. docker（仅在构建 mesa-switch NVK 时需要）；meson/ninja/flex/bison/python3（OpenGL）
#   3. 写入 /opt/devkitpro/portlibs/switch 需要 root：脚本仅在安装阶段自动调用 sudo，
#      请勿用 `sudo make switch-portlibs` / `sudo bash 本脚本` 整体运行（会找不到当前用户的 cargo/构建缓存，
#      并把用户目录下的编译产物变成 root 属主）。也可设 VN_NO_SUDO=1 只做 stage。
#
# 自编库来源与 pin：
#   SDL3        pdapandapda/SDL3-Switch  feat/switch-vulkan-wsi @ b19c1ad
#               (SnepOMatic develop/switch-sdl-3.4.0 + Switch Vulkan WSI / SDL renderer vulkan)
#   SDL_ttf     libsdl-org/SDL_ttf     @ 878ed6c
#   SDL_image   libsdl-org/SDL_image   @ d78dd65
#   mesa-switch pdapandapda/mesa-switch fix/switch-docker-nvk-rust-cross-rebased @ 130dd565c8b
#   plutovg     kernels/krkr/third_party/plutovg（本仓库内）
#
# 用法:
#   bash scripts/build_switch_portlibs.sh            # 构建全部并安装到 PREFIX
#   SKIP_MESA=1 bash scripts/build_switch_portlibs.sh  # 只重编 SDL3/ttf/image/plutovg
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"

if [ "$(id -u)" -eq 0 ] && [ -n "${SUDO_USER:-}" ]; then
    echo "[switch-portlibs] 请勿用 sudo 运行本目标：脚本会在安装阶段自动 sudo。" >&2
    echo "[switch-portlibs] 请以普通用户 ${SUDO_USER} 直接执行: make switch-portlibs" >&2
    echo "[switch-portlibs] （若只需跳过安装，可设 VN_NO_SUDO=1）" >&2
    exit 1
fi

export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
PREFIX="${PREFIX:-$DEVKITPRO/portlibs/switch}"
DEPS="${VN_SWITCH_DEPS:-$HOME/switch-portlibs}"
STAGE="${VN_SWITCH_STAGE:-$DEPS/stage}"
mkdir -p "$DEPS" "$STAGE"

git_clone_at() { # url dir ref
    if [ ! -d "$2/.git" ]; then
        git clone "$1" "$2"
    fi
    git -C "$2" fetch --all --tags --quiet || true
    git -C "$2" checkout -q "$3"
}

echo "[1/5] 准备源码到 $DEPS"
git_clone_at https://github.com/pdapandapda/SDL3-Switch.git "$DEPS/SDL3" feat/switch-vulkan-wsi
git_clone_at https://github.com/libsdl-org/SDL_ttf.git "$DEPS/SDL_ttf" 878ed6c
git_clone_at https://github.com/libsdl-org/SDL_image.git "$DEPS/SDL_image" d78dd65

install_stage() {
    local src="$1"
    if [ "${VN_NO_SUDO:-0}" = "1" ] || [ "$(id -u)" -eq 0 ]; then
        mkdir -p "$PREFIX"
        cp -a "$src"/. "$PREFIX"/
        return
    fi
    # 不能只看 PREFIX 目录是否可写：目录可能被 chown 成用户，但里面已有 root 属主的
    # dkp-pacman 文件（如 libSDL3.a / pkgconfig/*.pc），普通 cp 会 Permission denied。
    # 先尝试普通用户安装；只要有任何文件写不进去，就整体改用 sudo 重装一遍（凭据缓存，提示一次）。
    if mkdir -p "$PREFIX" 2>/dev/null && cp -a "$src"/. "$PREFIX"/ 2>/dev/null; then
        return
    fi
    echo "[sudo] 安装 $(basename "$src") -> $PREFIX"
    sudo mkdir -p "$PREFIX"
    sudo cp -a "$src"/. "$PREFIX"/
}

build_sdl3() {
    echo "[2/5] 构建 SDL3"
    cmake -S "$DEPS/SDL3" -B "$DEPS/SDL3/build-switch" \
        -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$STAGE/sdl3" \
        -DSDL_STATIC=ON -DSDL_SHARED=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_VULKAN=ON -DSDL_RENDER_VULKAN=ON
    cmake --build "$DEPS/SDL3/build-switch" -j"$(nproc)"
    rm -rf "$STAGE/sdl3" && cmake --install "$DEPS/SDL3/build-switch"
    install_stage "$STAGE/sdl3"
}

build_sdl_ttf_image() {
    echo "[3/5] 构建 SDL3_ttf / SDL3_image"
    cmake -S "$DEPS/SDL_ttf" -B "$DEPS/SDL_ttf/build-switch" \
        -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$STAGE/sdl3_ttf" \
        -DCMAKE_PREFIX_PATH="$PREFIX" -DBUILD_SHARED_LIBS=OFF \
        -DSDLTTF_SHARED=OFF -DSDLTTF_STATIC=ON -DSDLTTF_SAMPLES=OFF \
        -DSDLTTF_PLUTOSVG=OFF -DSDLTTF_HARFBUZZ=ON
    cmake --build "$DEPS/SDL_ttf/build-switch" -j"$(nproc)"
    rm -rf "$STAGE/sdl3_ttf" && cmake --install "$DEPS/SDL_ttf/build-switch"
    install_stage "$STAGE/sdl3_ttf"

    cmake -S "$DEPS/SDL_image" -B "$DEPS/SDL_image/build-switch" \
        -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$STAGE/sdl3_image" \
        -DCMAKE_PREFIX_PATH="$PREFIX" -DBUILD_SHARED_LIBS=OFF \
        -DSDLIMAGE_AVIF=OFF -DSDLIMAGE_ANI=OFF -DSDLIMAGE_SAMPLES=OFF
    cmake --build "$DEPS/SDL_image/build-switch" -j"$(nproc)"
    rm -rf "$STAGE/sdl3_image" && cmake --install "$DEPS/SDL_image/build-switch"
    install_stage "$STAGE/sdl3_image"
}

build_plutovg() {
    echo "[4/5] 构建 Switch 版 plutovg + 占位 glad"
    cmake -S "$ROOT/kernels/krkr/third_party/plutovg" -B "$DEPS/plutovg-build" \
        -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" \
        -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
        -DPLUTOVG_BUILD_EXAMPLES=OFF -DPLUTOVG_DISABLE_FONT_FACE_CACHE_LOAD=ON \
        -DPLUTOVG_ENABLE_IMAGE_WRITE=ON -DCMAKE_INSTALL_PREFIX="$STAGE/plutovg"
    cmake --build "$DEPS/plutovg-build" -j"$(nproc)"
    rm -rf "$STAGE/plutovg" && cmake --install "$DEPS/plutovg-build"
    # krkr 仅链接 -lglad 占位（实际 GL 入口经 SDL_GL_GetProcAddress 加载）
    mkdir -p "$STAGE/plutovg/lib"
    [ -f "$STAGE/plutovg/lib/libglad.a" ] || ar rcs "$STAGE/plutovg/lib/libglad.a"
    install_stage "$STAGE/plutovg"
}

build_mesa() {
    echo "[5/5] 构建 mesa-switch（OpenGL/EGL + NVK Vulkan）"
    git_clone_at https://github.com/pdapandapda/mesa-switch.git "$DEPS/mesa-switch" \
        fix/switch-docker-nvk-rust-cross-rebased
    (
        cd "$DEPS/mesa-switch"
        DESTDIR="$STAGE/mesa-gl" ./build-opengl.sh
        [ -n "${SKIP_DOCKER:-}" ] || ./build-switch.sh
    )
    install_stage "$STAGE/mesa-gl/opt/devkitpro/portlibs/switch"
    if [ -f "$DEPS/mesa-switch/builddir-switch/src/nouveau/vulkan/libvulkan.a" ]; then
        mkdir -p "$STAGE/mesa-vk/include" "$STAGE/mesa-vk/lib"
        cp -f "$DEPS/mesa-switch/builddir-switch/src/nouveau/vulkan/libvulkan.a" "$STAGE/mesa-vk/lib/"
        cp -a "$DEPS/mesa-switch/include/vulkan" "$STAGE/mesa-vk/include/"
        cp -a "$DEPS/mesa-switch/include/vk_video" "$STAGE/mesa-vk/include/" 2>/dev/null || true
        install_stage "$STAGE/mesa-vk"
    fi
}

build_sdl3
build_sdl_ttf_image
build_plutovg
if [ "${SKIP_MESA:-0}" = "1" ]; then
    echo "[5/5] 跳过 mesa-switch（SKIP_MESA=1）"
else
    build_mesa
fi
echo "[switch-portlibs] 完成。若未自动安装，请手动执行："
echo "  sudo cp -a $STAGE/. $PREFIX/"
