/* Backend dispatch for the Switch renderer; see gpu.h. */
#include "gpu.h"

static SiglusGpuBackend g_backend = SiglusGpuBackend_Deko3d;

void siglus_gpu_select_backend(SiglusGpuBackend backend) {
    g_backend = backend;
}

SiglusGpuBackend siglus_gpu_selected_backend(void) {
    return g_backend;
}

void siglus_gpu_init(void) {
    if (g_backend == SiglusGpuBackend_Vulkan) siglus_vk_init();
    else siglus_dk_init();
}

void siglus_gpu_exit(void) {
    if (g_backend == SiglusGpuBackend_Vulkan) siglus_vk_exit();
    else siglus_dk_exit();
}

uint32_t siglus_gpu_display_width(void) {
    return g_backend == SiglusGpuBackend_Vulkan ? siglus_vk_display_width() : siglus_dk_display_width();
}

uint32_t siglus_gpu_display_height(void) {
    return g_backend == SiglusGpuBackend_Vulkan ? siglus_vk_display_height() : siglus_dk_display_height();
}

uint32_t siglus_gpu_program(const char* name) {
    return g_backend == SiglusGpuBackend_Vulkan ? siglus_vk_program(name) : siglus_dk_program(name);
}

int32_t siglus_gpu_texture_create(uint32_t width, uint32_t height, uint32_t mip_levels, uint32_t flags) {
    return g_backend == SiglusGpuBackend_Vulkan
               ? siglus_vk_texture_create(width, height, mip_levels, flags)
               : siglus_dk_texture_create(width, height, mip_levels, flags);
}

void siglus_gpu_texture_upload(int32_t id, uint32_t level, const uint8_t* rgba, uint32_t width, uint32_t height) {
    if (g_backend == SiglusGpuBackend_Vulkan) siglus_vk_texture_upload(id, level, rgba, width, height);
    else siglus_dk_texture_upload(id, level, rgba, width, height);
}

void siglus_gpu_texture_destroy(int32_t id) {
    if (g_backend == SiglusGpuBackend_Vulkan) siglus_vk_texture_destroy(id);
    else siglus_dk_texture_destroy(id);
}

bool siglus_gpu_texture_read(int32_t id, uint8_t* rgba) {
    return g_backend == SiglusGpuBackend_Vulkan ? siglus_vk_texture_read(id, rgba)
                                                : siglus_dk_texture_read(id, rgba);
}

bool siglus_gpu_begin_frame(void) {
    return g_backend == SiglusGpuBackend_Vulkan ? siglus_vk_begin_frame() : siglus_dk_begin_frame();
}

void siglus_gpu_begin_pass(int32_t target, const float* clear_color, bool clear_depth, int32_t clear_stencil) {
    if (g_backend == SiglusGpuBackend_Vulkan) siglus_vk_begin_pass(target, clear_color, clear_depth, clear_stencil);
    else siglus_dk_begin_pass(target, clear_color, clear_depth, clear_stencil);
}

void siglus_gpu_clear_stencil(uint8_t value) {
    if (g_backend == SiglusGpuBackend_Vulkan) siglus_vk_clear_stencil(value);
    else siglus_dk_clear_stencil(value);
}

void siglus_gpu_draw(const SiglusGpuDraw* draw) {
    if (g_backend == SiglusGpuBackend_Vulkan) siglus_vk_draw(draw);
    else siglus_dk_draw(draw);
}

void siglus_gpu_end_frame(bool present) {
    if (g_backend == SiglusGpuBackend_Vulkan) siglus_vk_end_frame(present);
    else siglus_dk_end_frame(present);
}
