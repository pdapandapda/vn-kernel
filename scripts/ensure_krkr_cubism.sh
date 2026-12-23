#!/usr/bin/env bash
# 给本地放置的 Live2D Cubism SDK（kernels/krkr/cpp/plugins/cubism，按 .gitignore
# 不进仓库）打上 krkrsdl3 Vulkan 直读 Live2D 所需补丁：
#   - SDK Vulkan 渲染器：内嵌核心 SPIR-V、只建 5.2 管线、修复命令缓冲/布局/析构
#   - CubismRenderer::Create 按引擎后端分派 Vulkan / OpenGLES2
# 幂等：已打过补丁时直接跳过；SDK 不存在时也跳过（由使用者的本地 SDK 提供）。
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
SDK="$ROOT/kernels/krkr/cpp/plugins/cubism/Framework"
PATCH="$ROOT/kernels/krkr/patches/cubism_framework_krkr.patch"
if [ ! -d "$SDK" ]; then
    echo "[krkr-cubism] SDK dir not found: $SDK (skip patch)" >&2
    exit 0
fi
if grep -q "KrkrCreateCubismRendererVulkan" "$SDK/Rendering/OpenGL/CubismRenderer_OpenGLES2.cpp" 2>/dev/null && \
   [ -f "$SDK/Rendering/Vulkan/Shaders/embedded_spirv.inc" ]; then
    exit 0
fi
patch -p1 -d "$ROOT/kernels/krkr/cpp/plugins/cubism" < "$PATCH"
echo "[krkr-cubism] patched Cubism Framework for Vulkan direct Live2D"
