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
    # 旧版已打过补丁的 SDK：补上 Vulkan 渲染器对强制隐藏 Drawable（马赛克层）的检查
    VKSRC="$SDK/Rendering/Vulkan/CubismRenderer_Vulkan.cpp"
    if [ -f "$VKSRC" ] && ! grep -q "IsDrawableForceHidden(drawableIndex)" "$VKSRC"; then
        python3 - "$VKSRC" <<'PY'
import sys
p = sys.argv[1]
s = open(p, encoding="utf-8").read()
old = """    if (!GetModel()->GetDrawableDynamicFlagIsVisible(drawableIndex))
    {
        return;
    }
"""
new = old + """    // 马赛克等被宿主强制隐藏的 Drawable（与 OpenGLES2 渲染器一致）
    if (GetModel()->IsDrawableForceHidden(drawableIndex))
    {
        return;
    }
"""
if old in s and "IsDrawableForceHidden(drawableIndex)" not in s:
    s = s.replace(old, new, 1)
    open(p, "w", encoding="utf-8").write(s)
    print("[krkr-cubism] patched old SDK: Vulkan force-hidden drawables")
PY
    fi
    if [ -f "$VKSRC" ] && ! grep -q 'vkWaitForFences(s_device, 1, &fence' "$VKSRC"; then
        python3 - "$VKSRC" <<'PY'
import sys
p = sys.argv[1]
s = open(p, encoding="utf-8").read()
old = """    SubmitCommand(updateCommandBuffer, _updateFinishedSemaphores[_commandBufferCurrent]);
    SubmitCommand(drawCommandBuffer, VK_NULL_HANDLE, _updateFinishedSemaphores[_commandBufferCurrent]);

    PostDraw();
}"""
new = """    SubmitCommand(updateCommandBuffer, _updateFinishedSemaphores[_commandBufferCurrent]);
    {
        // 等待本帧 Live2D 绘制真正完成：插件直接提交与引擎合成/呈现分属不同
        // vkQueueSubmit，缺少依赖时 Mesa 可能在写入完成前采样目标，出现闪帧/错帧。
        VkFenceCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        VkFence fence = VK_NULL_HANDLE;
        vkCreateFence(s_device, &fci, nullptr, &fence);
        vkEndCommandBuffer(drawCommandBuffer);
        VkSubmitInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &drawCommandBuffer;
        VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_VERTEX_INPUT_BIT |
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSemaphore waitSem = _updateFinishedSemaphores[_commandBufferCurrent];
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &waitSem;
        si.pWaitDstStageMask = &waitStage;
        vkQueueSubmit(s_queue, 1, &si, fence);
        if (fence != VK_NULL_HANDLE)
        {
            vkWaitForFences(s_device, 1, &fence, VK_TRUE, UINT64_MAX);
            vkDestroyFence(s_device, fence, nullptr);
        }
        else
        {
            vkQueueWaitIdle(s_queue);
        }
    }

    PostDraw();
}"""
if old in s and "vkWaitForFences(s_device, 1, &fence" not in s:
    s = s.replace(old, new, 1)
    open(p, "w", encoding="utf-8").write(s)
    print("[krkr-cubism] patched old SDK: wait Live2D draw fence")
PY
    fi
    exit 0
fi
patch -p1 -d "$ROOT/kernels/krkr/cpp/plugins/cubism" < "$PATCH"
echo "[krkr-cubism] patched Cubism Framework for Vulkan direct Live2D"
