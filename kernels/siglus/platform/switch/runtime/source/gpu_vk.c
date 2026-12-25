/* Vulkan (NVK / mesa-switch) backend of the Switch renderer; see gpu.h.
 *
 * Mirrors the deko3d layer in gpu.c: the Rust side plans every frame and
 * draws through the same SiglusGpuDraw descriptions and translated WGSL
 * shaders (this backend loads their SPIR-V form from romfs:/shaders/NAME.spv).
 * The swapchain is presented through VK_NN_vi_surface on libnx's default
 * NWindow, the same path krkrsdl3's Vulkan backend uses on Switch.
 */
#include "gpu.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <switch.h>
#include <vulkan/vulkan.h>

void siglus_switch_log_message(const char* message);

enum {
    DisplayWidth = 1280,
    DisplayHeight = 720,
    FrameSlots = 2,
    MaxTextures = 4096,
    MaxPrograms = 32,
    MaxDeferred = 256,
    MaxLevels = 16,
    MaxPipelines = 1024,
    SetsPerFrame = 4096,
    MaxSwapImages = 8,
    RingSize = 32 * 1024 * 1024,
    MaxTempBuffers = 256,
    DummyUniformSize = 256,
};

static void vk_logf(const char* fmt, ...) {
    char buffer[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    size_t len = strlen(buffer);
    if (len + 1 < sizeof(buffer)) {
        buffer[len] = '\n';
        buffer[len + 1] = 0;
    }
    siglus_switch_log_message(buffer);
}

static bool vk_check(VkResult result, const char* what) {
    if (result == VK_SUCCESS) return true;
    vk_logf("siglus_switch: vk %s failed (%d)", what, (int) result);
    return false;
}

typedef struct Texture {
    bool used;
    bool render_target;
    uint32_t width, height, mip_levels;
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    VkImageView level_views[MaxLevels];
    VkImage depth_image;
    VkDeviceMemory depth_memory;
    VkImageView depth_view;
    VkImageLayout layout;
    bool depth_ready;
} Texture;

typedef struct FrameSlot {
    VkCommandPool pool;
    VkCommandBuffer cmd;
    VkFence fence;
    bool fence_pending;
    VkSemaphore acquire_sem;
    VkDescriptorPool desc_pool;
    VkBuffer ring;
    VkDeviceMemory ring_memory;
    uint8_t* ring_ptr;
    uint32_t ring_used;
    int32_t deferred[MaxDeferred];
    uint32_t deferred_count;
    VkBuffer temp_buffers[MaxTempBuffers];
    VkDeviceMemory temp_memories[MaxTempBuffers];
    uint32_t temp_buffer_count;
} FrameSlot;

typedef struct Program {
    VkShaderModule module;
    VkShaderStageFlagBits stage;
    const char* entry;
    char name[32];
} Program;

typedef struct PipeKey {
    uint32_t vertex_program;
    uint32_t fragment_program;
    uint32_t stride;
    SiglusGpuVertexAttrib attribs[SiglusGpuMaxVertexAttribs];
    uint8_t blend_enable;
    uint8_t color_op, color_src, color_dst;
    uint8_t alpha_op, alpha_src, alpha_dst;
    uint8_t color_write_mask;
    uint8_t depth_test, depth_write, depth_compare;
    uint8_t stencil_enable, stencil_compare, stencil_fail, stencil_depth_fail, stencil_pass;
    uint8_t cull_mode, front_face;
    VkFormat color_format;
} PipeKey;

typedef struct PipelineEntry {
    PipeKey key;
    VkPipeline pipeline;
} PipelineEntry;

typedef struct ProgramDesc {
    const char* name;
    const char* entry;
    VkShaderStageFlagBits stage;
} ProgramDesc;

static const ProgramDesc kPrograms[] = {
    {"sprite_vsh", "vs_sprite_2d", VK_SHADER_STAGE_VERTEX_BIT},
    {"sprite_fsh", "fs_sprite_2d", VK_SHADER_STAGE_FRAGMENT_BIT},
    {"mesh_vsh", "vs_mesh_static", VK_SHADER_STAGE_VERTEX_BIT},
    {"mesh_fsh", "fs_mesh_unlit", VK_SHADER_STAGE_FRAGMENT_BIT},
    {"shadow_vsh", "vs_shadow_static", VK_SHADER_STAGE_VERTEX_BIT},
    {"shadow_fsh", "fs_shadow_map", VK_SHADER_STAGE_FRAGMENT_BIT},
    {"wipe_vsh", "vs_main", VK_SHADER_STAGE_VERTEX_BIT},
    {"wipe_fsh", "fs_main", VK_SHADER_STAGE_FRAGMENT_BIT},
    {"page_vsh", "vs_main", VK_SHADER_STAGE_VERTEX_BIT},
    {"page_fsh", "fs_main", VK_SHADER_STAGE_FRAGMENT_BIT},
    {"emote_vsh", "vs_main", VK_SHADER_STAGE_VERTEX_BIT},
    {"emote_fsh", "fs_main", VK_SHADER_STAGE_FRAGMENT_BIT},
};

/* Texture unit -> descriptor binding in the WGSL modules.  The sampler of
 * a unit always sits at binding+1 (combined image-sampler emulation). */
static const uint32_t kTextureBindings[SiglusGpuMaxTextureUnits] = {0, 2, 4, 6, 8, 14, 16, 10};
static const VkFormat kDepthFormat = VK_FORMAT_D24_UNORM_S8_UINT;
static const VkFormat kTargetFormat = VK_FORMAT_R8G8B8A8_UNORM;

static VkInstance g_instance;
static VkPhysicalDevice g_phys;
static VkDevice g_device;
static VkQueue g_queue;
static uint32_t g_queue_family;
static VkSurfaceKHR g_surface;
static VkSwapchainKHR g_swapchain;
static VkFormat g_swap_format = VK_FORMAT_B8G8R8A8_UNORM;
static VkExtent2D g_swap_extent;
static uint32_t g_swap_count;
static VkImage g_swap_images[MaxSwapImages];
static VkImageView g_swap_views[MaxSwapImages];
static VkImageView g_swap_depth_view;
static VkImage g_swap_depth_image;
static VkDeviceMemory g_swap_depth_memory;
static bool g_swap_depth_ready;
static VkSemaphore g_render_done[MaxSwapImages];

static VkDescriptorSetLayout g_desc_layout;
static VkPipelineLayout g_pipeline_layout;
static VkSampler g_samplers[SiglusGpuSamplerCount];
static VkImage g_white_image;
static VkDeviceMemory g_white_memory;
static VkImageView g_white_view;
static VkCommandPool g_oneshot_pool;
static uint32_t g_min_ubo_align = 64;

static Texture g_textures[MaxTextures];
static Program g_programs[MaxPrograms];
static uint32_t g_program_count;
static FrameSlot g_slots[FrameSlots];
static FrameSlot* g_current;
static bool g_recording;
static bool g_frame_active;
static bool g_pass_active;
static int32_t g_pass_target = -2; /* -2: none, -1: display, >=0 texture id */
static uint32_t g_pass_width, g_pass_height;
static VkFormat g_pass_format = VK_FORMAT_UNDEFINED;
static int32_t g_swap_index = -1;
static bool g_acquire_pending;
static uint32_t g_frame_number;
static PipelineEntry g_pipelines[MaxPipelines];
static uint32_t g_pipeline_count;
static bool g_logged_ring_full;
static bool g_init_failed;

/* ---- small helpers ---------------------------------------------------- */

static uint32_t find_memory_type(uint32_t type_bits, VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties memory_properties;
    vkGetPhysicalDeviceMemoryProperties(g_phys, &memory_properties);
    for (uint32_t i = 0; i < memory_properties.memoryTypeCount; ++i) {
        if ((type_bits & (1u << i)) &&
            (memory_properties.memoryTypes[i].propertyFlags & props) == props) {
            return i;
        }
    }
    return UINT32_MAX;
}

static bool create_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props,
                          VkBuffer* buffer, VkDeviceMemory* memory, uint8_t** mapped) {
    VkBufferCreateInfo info;
    memset(&info, 0, sizeof(info));
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = size;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (!vk_check(vkCreateBuffer(g_device, &info, NULL, buffer), "create buffer")) return false;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(g_device, *buffer, &req);
    const uint32_t type = find_memory_type(req.memoryTypeBits, props);
    if (type == UINT32_MAX) {
        vk_logf("siglus_switch: vk no memory type for buffer");
        return false;
    }
    VkMemoryAllocateInfo alloc;
    memset(&alloc, 0, sizeof(alloc));
    alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc.allocationSize = req.size;
    alloc.memoryTypeIndex = type;
    if (!vk_check(vkAllocateMemory(g_device, &alloc, NULL, memory), "allocate buffer memory")) return false;
    if (!vk_check(vkBindBufferMemory(g_device, *buffer, *memory, 0), "bind buffer")) return false;
    if (mapped) {
        if (!vk_check(vkMapMemory(g_device, *memory, 0, VK_WHOLE_SIZE, 0, (void**) mapped), "map buffer")) {
            return false;
        }
    }
    return true;
}

static bool create_image_2d(uint32_t width, uint32_t height, uint32_t mip_levels, VkFormat format,
                            VkImageUsageFlags usage, VkImage* image, VkDeviceMemory* memory) {
    VkImageCreateInfo info;
    memset(&info, 0, sizeof(info));
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent.width = width;
    info.extent.height = height;
    info.extent.depth = 1;
    info.mipLevels = mip_levels;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (!vk_check(vkCreateImage(g_device, &info, NULL, image), "create image")) return false;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(g_device, *image, &req);
    const uint32_t type = find_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type == UINT32_MAX) {
        vk_logf("siglus_switch: vk no memory type for image");
        return false;
    }
    VkMemoryAllocateInfo alloc;
    memset(&alloc, 0, sizeof(alloc));
    alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc.allocationSize = req.size;
    alloc.memoryTypeIndex = type;
    if (!vk_check(vkAllocateMemory(g_device, &alloc, NULL, memory), "allocate image memory")) return false;
    if (!vk_check(vkBindImageMemory(g_device, *image, *memory, 0), "bind image")) return false;
    return true;
}

static VkImageView create_image_view(VkImage image, VkFormat format, VkImageAspectFlags aspect,
                                     uint32_t base_level, uint32_t level_count) {
    VkImageViewCreateInfo info;
    memset(&info, 0, sizeof(info));
    info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    info.image = image;
    info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    info.format = format;
    info.subresourceRange.aspectMask = aspect;
    info.subresourceRange.baseMipLevel = base_level;
    info.subresourceRange.levelCount = level_count;
    info.subresourceRange.baseArrayLayer = 0;
    info.subresourceRange.layerCount = 1;
    VkImageView view = VK_NULL_HANDLE;
    if (!vk_check(vkCreateImageView(g_device, &info, NULL, &view), "create image view")) return VK_NULL_HANDLE;
    return view;
}

static void cmd_transition(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to,
                           VkImageAspectFlags aspect) {
    VkImageMemoryBarrier barrier;
    memset(&barrier, 0, sizeof(barrier));
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = aspect;
    barrier.subresourceRange.baseMipLevel = 0;
    barrier.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount = 1;
    barrier.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0,
                         0, NULL, 0, NULL, 1, &barrier);
}

/* ---- enum translation -------------------------------------------------- */

static VkBlendOp map_blend_op(uint8_t op) {
    switch (op) {
        case 2: return VK_BLEND_OP_SUBTRACT;
        case 3: return VK_BLEND_OP_REVERSE_SUBTRACT;
        case 4: return VK_BLEND_OP_MIN;
        case 5: return VK_BLEND_OP_MAX;
        case 1:
        default: return VK_BLEND_OP_ADD;
    }
}

static VkBlendFactor map_blend_factor(uint8_t factor) {
    switch (factor) {
        case 1: return VK_BLEND_FACTOR_ZERO;
        case 2: return VK_BLEND_FACTOR_ONE;
        case 3: return VK_BLEND_FACTOR_SRC_COLOR;
        case 4: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case 5: return VK_BLEND_FACTOR_SRC_ALPHA;
        case 6: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        case 7: return VK_BLEND_FACTOR_DST_ALPHA;
        case 8: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
        case 9: return VK_BLEND_FACTOR_DST_COLOR;
        case 10: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
        case 11: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
        case 16: return VK_BLEND_FACTOR_SRC1_COLOR;
        case 17: return VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR;
        case 18: return VK_BLEND_FACTOR_SRC1_ALPHA;
        case 19: return VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA;
        case (1 | 0x20): return VK_BLEND_FACTOR_CONSTANT_COLOR;
        case (2 | 0x20): return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
        case (3 | 0x20): return VK_BLEND_FACTOR_CONSTANT_ALPHA;
        case (4 | 0x20): return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
        default: return VK_BLEND_FACTOR_ONE;
    }
}

static VkCompareOp map_compare(uint8_t op) {
    switch (op) {
        case 1: return VK_COMPARE_OP_NEVER;
        case 2: return VK_COMPARE_OP_LESS;
        case 3: return VK_COMPARE_OP_EQUAL;
        case 4: return VK_COMPARE_OP_LESS_OR_EQUAL;
        case 5: return VK_COMPARE_OP_GREATER;
        case 6: return VK_COMPARE_OP_NOT_EQUAL;
        case 7: return VK_COMPARE_OP_GREATER_OR_EQUAL;
        case 8: return VK_COMPARE_OP_ALWAYS;
        default: return VK_COMPARE_OP_ALWAYS;
    }
}

static VkStencilOp map_stencil_op(uint8_t op) {
    switch (op) {
        case 1: return VK_STENCIL_OP_KEEP;
        case 2: return VK_STENCIL_OP_ZERO;
        case 3: return VK_STENCIL_OP_REPLACE;
        case 4: return VK_STENCIL_OP_INCREMENT_AND_CLAMP;
        case 5: return VK_STENCIL_OP_DECREMENT_AND_CLAMP;
        case 6: return VK_STENCIL_OP_INVERT;
        case 7: return VK_STENCIL_OP_INCREMENT_AND_WRAP;
        case 8: return VK_STENCIL_OP_DECREMENT_AND_WRAP;
        default: return VK_STENCIL_OP_KEEP;
    }
}

static VkCullModeFlags map_cull(uint8_t cull) {
    switch (cull) {
        case 1: return VK_CULL_MODE_FRONT_BIT;
        case 2: return VK_CULL_MODE_BACK_BIT;
        default: return VK_CULL_MODE_NONE;
    }
}

static VkFrontFace map_front(uint8_t front) {
    return front == 0 ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
}

/* ---- ring buffer ------------------------------------------------------- */

static uint32_t ring_alloc(uint32_t size, uint32_t align) {
    if (!g_current || align == 0) return UINT32_MAX;
    const uint32_t start = (g_current->ring_used + align - 1) & ~(align - 1);
    if (start > RingSize || size > RingSize - start) {
        if (!g_logged_ring_full) {
            g_logged_ring_full = true;
            vk_logf("siglus_switch: vk frame ring full; draws skipped");
        }
        return UINT32_MAX;
    }
    g_current->ring_used = start + size;
    return start;
}

/* ---- deferred texture destruction -------------------------------------- */

static void defer_texture(int32_t id) {
    FrameSlot* slot = &g_slots[g_frame_number % FrameSlots];
    if (slot->deferred_count >= MaxDeferred) {
        vkQueueWaitIdle(g_queue);
        Texture* t = &g_textures[id];
        if (t->image) vkDestroyImage(g_device, t->image, NULL);
        if (t->memory) vkFreeMemory(g_device, t->memory, NULL);
        if (t->depth_image) vkDestroyImage(g_device, t->depth_image, NULL);
        if (t->depth_memory) vkFreeMemory(g_device, t->depth_memory, NULL);
        memset(t, 0, sizeof(*t));
        return;
    }
    slot->deferred[slot->deferred_count++] = id;
}

static void destroy_texture_now(Texture* t) {
    for (uint32_t i = 0; i < MaxLevels; ++i) {
        if (t->level_views[i]) vkDestroyImageView(g_device, t->level_views[i], NULL);
    }
    if (t->view) vkDestroyImageView(g_device, t->view, NULL);
    if (t->image) vkDestroyImage(g_device, t->image, NULL);
    if (t->memory) vkFreeMemory(g_device, t->memory, NULL);
    if (t->depth_view) vkDestroyImageView(g_device, t->depth_view, NULL);
    if (t->depth_image) vkDestroyImage(g_device, t->depth_image, NULL);
    if (t->depth_memory) vkFreeMemory(g_device, t->depth_memory, NULL);
    memset(t, 0, sizeof(*t));
}

static void release_deferred(FrameSlot* slot) {
    for (uint32_t i = 0; i < slot->deferred_count; ++i) {
        const int32_t id = slot->deferred[i];
        if (id >= 0 && id < MaxTextures && g_textures[id].used) {
            destroy_texture_now(&g_textures[id]);
        }
    }
    slot->deferred_count = 0;
    for (uint32_t i = 0; i < slot->temp_buffer_count; ++i) {
        if (slot->temp_buffers[i]) vkDestroyBuffer(g_device, slot->temp_buffers[i], NULL);
        if (slot->temp_memories[i]) vkFreeMemory(g_device, slot->temp_memories[i], NULL);
    }
    slot->temp_buffer_count = 0;
}

/* ---- synchronisation helpers ------------------------------------------ */

static bool submit_recorded(bool wait_acquire, VkFence fence, bool signal_done, uint32_t done_index) {
    if (!g_recording) return false;
    vkEndCommandBuffer(g_current->cmd);
    VkSemaphore wait_sem = VK_NULL_HANDLE;
    if (wait_acquire && g_acquire_pending) {
        wait_sem = g_current->acquire_sem;
        g_acquire_pending = false;
    }
    VkSemaphore signal_sem = VK_NULL_HANDLE;
    if (signal_done && done_index < g_swap_count) signal_sem = g_render_done[done_index];
    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo submit;
    memset(&submit, 0, sizeof(submit));
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.waitSemaphoreCount = wait_sem != VK_NULL_HANDLE ? 1 : 0;
    submit.pWaitSemaphores = wait_sem != VK_NULL_HANDLE ? &wait_sem : NULL;
    submit.pWaitDstStageMask = wait_sem != VK_NULL_HANDLE ? &wait_stage : NULL;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &g_current->cmd;
    submit.signalSemaphoreCount = signal_sem != VK_NULL_HANDLE ? 1 : 0;
    submit.pSignalSemaphores = signal_sem != VK_NULL_HANDLE ? &signal_sem : NULL;
    if (fence != VK_NULL_HANDLE) vkResetFences(g_device, 1, &g_current->fence);
    VkResult result = vkQueueSubmit(g_queue, 1, &submit, fence);
    if (!vk_check(result, "queue submit")) return false;
    if (fence != VK_NULL_HANDLE) g_current->fence_pending = true;
    return true;
}

static bool begin_command_buffer(void) {
    VkCommandBufferBeginInfo begin;
    memset(&begin, 0, sizeof(begin));
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    return vk_check(vkBeginCommandBuffer(g_current->cmd, &begin), "begin command buffer");
}

/* ---- rendering pass via dynamic rendering ------------------------------ */

static void end_pass(void) {
    if (!g_pass_active) return;
    vkCmdEndRendering(g_current->cmd);
    if (g_pass_target >= 0 && g_pass_target < MaxTextures) {
        Texture* t = &g_textures[g_pass_target];
        if (t->used && t->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
            cmd_transition(g_current->cmd, t->image, t->layout,
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
            t->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }
    }
    g_pass_active = false;
    g_pass_target = -2;
}

static bool begin_rendering_internal(int32_t target, bool clear_color, const float* color,
                                     bool clear_depth, int32_t clear_stencil) {
    VkImageView color_view = VK_NULL_HANDLE;
    VkImageView depth_view = VK_NULL_HANDLE;
    uint32_t width, height;
    VkFormat format;
    if (target < 0) {
        if (g_swap_index < 0) {
            VkResult res = vkAcquireNextImageKHR(g_device, g_swapchain, UINT64_MAX,
                                                 g_current->acquire_sem, VK_NULL_HANDLE, (uint32_t*) &g_swap_index);
            if (res == VK_ERROR_OUT_OF_DATE_KHR || res == VK_SUBOPTIMAL_KHR) {
                g_swap_index = -1;
                return false;
            }
            if (!vk_check(res, "acquire swapchain image")) {
                g_swap_index = -1;
                return false;
            }
            g_acquire_pending = true;
            cmd_transition(g_current->cmd, g_swap_images[g_swap_index], VK_IMAGE_LAYOUT_UNDEFINED,
                           VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
        }
        color_view = g_swap_views[g_swap_index];
        depth_view = g_swap_depth_view;
        if (!g_swap_depth_ready) {
            cmd_transition(g_current->cmd, g_swap_depth_image, VK_IMAGE_LAYOUT_UNDEFINED,
                           VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                           VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT);
            g_swap_depth_ready = true;
        }
        width = DisplayWidth;
        height = DisplayHeight;
        format = g_swap_format;
    } else {
        if (target >= MaxTextures || !g_textures[target].used || !g_textures[target].render_target) {
            return false;
        }
        Texture* t = &g_textures[target];
        if (t->layout != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
            cmd_transition(g_current->cmd, t->image, t->layout,
                           VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
            t->layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
        if (!t->depth_ready) {
            cmd_transition(g_current->cmd, t->depth_image, VK_IMAGE_LAYOUT_UNDEFINED,
                           VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                           VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT);
            t->depth_ready = true;
        }
        color_view = t->view;
        depth_view = t->depth_view;
        width = t->width;
        height = t->height;
        format = kTargetFormat;
    }
    (void) color_view;

    VkRenderingAttachmentInfo color_attachment;
    memset(&color_attachment, 0, sizeof(color_attachment));
    color_attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color_attachment.imageView = color_view;
    color_attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color_attachment.loadOp = clear_color ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    color_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    if (clear_color && color) {
        color_attachment.clearValue.color.float32[0] = color[0];
        color_attachment.clearValue.color.float32[1] = color[1];
        color_attachment.clearValue.color.float32[2] = color[2];
        color_attachment.clearValue.color.float32[3] = color[3];
    }

    const bool depth_clear = clear_depth || clear_stencil >= 0;
    VkRenderingAttachmentInfo depth_attachment;
    memset(&depth_attachment, 0, sizeof(depth_attachment));
    depth_attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    depth_attachment.imageView = depth_view;
    depth_attachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depth_attachment.loadOp = depth_clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    depth_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depth_attachment.clearValue.depthStencil.depth = 1.0f;
    depth_attachment.clearValue.depthStencil.stencil = clear_stencil >= 0 ? (uint32_t) clear_stencil : 0u;

    VkRenderingInfo rendering;
    memset(&rendering, 0, sizeof(rendering));
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea.offset.x = 0;
    rendering.renderArea.offset.y = 0;
    rendering.renderArea.extent.width = width;
    rendering.renderArea.extent.height = height;
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color_attachment;
    rendering.pDepthAttachment = &depth_attachment;
    rendering.pStencilAttachment = &depth_attachment;
    vkCmdBeginRendering(g_current->cmd, &rendering);

    g_pass_active = true;
    g_pass_target = target;
    g_pass_width = width;
    g_pass_height = height;
    g_pass_format = format;
    return true;
}

/* Re-open the current pass with LOAD after a suspend (upload/read-back). */
static void resume_pass(void) {
    if (g_pass_active || g_pass_target == -2) return;
    const int32_t target = g_pass_target;
    if (!begin_rendering_internal(target, false, NULL, false, -1)) {
        vk_logf("siglus_switch: vk resume pass failed");
    }
}

/* ---- pipeline ---------------------------------------------------------- */

static bool pipe_key_equals(const PipeKey* a, const PipeKey* b) {
    return memcmp(a, b, sizeof(PipeKey)) == 0;
}

static VkPipeline get_pipeline(const SiglusGpuDraw* d, VkFormat color_format) {
    PipeKey key;
    memset(&key, 0, sizeof(key));
    key.vertex_program = d->vertex_program;
    key.fragment_program = d->fragment_program;
    key.stride = d->stride;
    memcpy(key.attribs, d->attribs, sizeof(key.attribs));
    key.blend_enable = d->blend_enable;
    key.color_op = d->color_op;
    key.color_src = d->color_src;
    key.color_dst = d->color_dst;
    key.alpha_op = d->alpha_op;
    key.alpha_src = d->alpha_src;
    key.alpha_dst = d->alpha_dst;
    key.color_write_mask = d->color_write_mask;
    key.depth_test = d->depth_test;
    key.depth_write = d->depth_write;
    key.depth_compare = d->depth_compare;
    key.stencil_enable = d->stencil_enable;
    key.stencil_compare = d->stencil_compare;
    key.stencil_fail = d->stencil_fail;
    key.stencil_depth_fail = d->stencil_depth_fail;
    key.stencil_pass = d->stencil_pass;
    key.cull_mode = d->cull_mode;
    key.front_face = d->front_face;
    key.color_format = color_format;

    for (uint32_t i = 0; i < g_pipeline_count; ++i) {
        if (pipe_key_equals(&g_pipelines[i].key, &key)) return g_pipelines[i].pipeline;
    }
    if (g_pipeline_count >= MaxPipelines) {
        vk_logf("siglus_switch: vk pipeline cache full");
        return VK_NULL_HANDLE;
    }
    if (d->vertex_program == 0 || d->vertex_program > g_program_count ||
        d->fragment_program == 0 || d->fragment_program > g_program_count) {
        return VK_NULL_HANDLE;
    }
    const Program* vs = &g_programs[d->vertex_program - 1];
    const Program* fs = &g_programs[d->fragment_program - 1];

    VkPipelineShaderStageCreateInfo stages[2];
    memset(stages, 0, sizeof(stages));
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs->module;
    stages[0].pName = vs->entry;
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs->module;
    stages[1].pName = fs->entry;

    VkVertexInputBindingDescription binding;
    binding.binding = 0;
    binding.stride = d->stride ? d->stride : 4;
    binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    VkVertexInputAttributeDescription attributes[SiglusGpuMaxVertexAttribs];
    uint32_t attribute_count = 0;
    for (uint32_t i = 0; i < SiglusGpuMaxVertexAttribs; ++i) {
        const uint32_t components = d->attribs[i].components;
        if (components == 0) continue;
        VkFormat format;
        switch (components) {
            case 1: format = VK_FORMAT_R32_SFLOAT; break;
            case 2: format = VK_FORMAT_R32G32_SFLOAT; break;
            case 3: format = VK_FORMAT_R32G32B32_SFLOAT; break;
            default: format = VK_FORMAT_R32G32B32A32_SFLOAT; break;
        }
        attributes[attribute_count].location = i;
        attributes[attribute_count].binding = 0;
        attributes[attribute_count].format = format;
        attributes[attribute_count].offset = d->attribs[i].offset;
        attribute_count++;
    }
    VkPipelineVertexInputStateCreateInfo vertex_input;
    memset(&vertex_input, 0, sizeof(vertex_input));
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex_input.vertexBindingDescriptionCount = 1;
    vertex_input.pVertexBindingDescriptions = &binding;
    vertex_input.vertexAttributeDescriptionCount = attribute_count;
    vertex_input.pVertexAttributeDescriptions = attributes;

    VkPipelineInputAssemblyStateCreateInfo input_assembly;
    memset(&input_assembly, 0, sizeof(input_assembly));
    input_assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    input_assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewport_state;
    memset(&viewport_state, 0, sizeof(viewport_state));
    viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport_state.viewportCount = 1;
    viewport_state.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterizer;
    memset(&rasterizer, 0, sizeof(rasterizer));
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.cullMode = map_cull(d->cull_mode);
    rasterizer.frontFace = map_front(d->front_face);
    rasterizer.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo multisample;
    memset(&multisample, 0, sizeof(multisample));
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkStencilOpState stencil;
    memset(&stencil, 0, sizeof(stencil));
    stencil.failOp = map_stencil_op(d->stencil_fail);
    stencil.passOp = map_stencil_op(d->stencil_pass);
    stencil.depthFailOp = map_stencil_op(d->stencil_depth_fail);
    stencil.compareOp = map_compare(d->stencil_compare);
    stencil.compareMask = 0xff;
    stencil.writeMask = 0xff;
    stencil.reference = 0;

    VkPipelineDepthStencilStateCreateInfo depth_stencil;
    memset(&depth_stencil, 0, sizeof(depth_stencil));
    depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth_stencil.depthTestEnable = d->depth_test ? VK_TRUE : VK_FALSE;
    depth_stencil.depthWriteEnable = d->depth_write ? VK_TRUE : VK_FALSE;
    depth_stencil.depthCompareOp = map_compare(d->depth_compare);
    depth_stencil.stencilTestEnable = d->stencil_enable ? VK_TRUE : VK_FALSE;
    depth_stencil.front = stencil;
    depth_stencil.back = stencil;

    VkPipelineColorBlendAttachmentState blend_attachment;
    memset(&blend_attachment, 0, sizeof(blend_attachment));
    blend_attachment.blendEnable = d->blend_enable ? VK_TRUE : VK_FALSE;
    blend_attachment.srcColorBlendFactor = map_blend_factor(d->color_src);
    blend_attachment.dstColorBlendFactor = map_blend_factor(d->color_dst);
    blend_attachment.colorBlendOp = map_blend_op(d->color_op);
    blend_attachment.srcAlphaBlendFactor = map_blend_factor(d->alpha_src);
    blend_attachment.dstAlphaBlendFactor = map_blend_factor(d->alpha_dst);
    blend_attachment.alphaBlendOp = map_blend_op(d->alpha_op);
    VkColorComponentFlags mask = 0;
    if (d->color_write_mask & 1) mask |= VK_COLOR_COMPONENT_R_BIT;
    if (d->color_write_mask & 2) mask |= VK_COLOR_COMPONENT_G_BIT;
    if (d->color_write_mask & 4) mask |= VK_COLOR_COMPONENT_B_BIT;
    if (d->color_write_mask & 8) mask |= VK_COLOR_COMPONENT_A_BIT;
    blend_attachment.colorWriteMask = mask;

    VkPipelineColorBlendStateCreateInfo color_blend;
    memset(&color_blend, 0, sizeof(color_blend));
    color_blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    color_blend.attachmentCount = 1;
    color_blend.pAttachments = &blend_attachment;

    static const VkDynamicState kDynamicStates[] = {
        VK_DYNAMIC_STATE_VIEWPORT,          VK_DYNAMIC_STATE_SCISSOR,
        VK_DYNAMIC_STATE_STENCIL_REFERENCE, VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
        VK_DYNAMIC_STATE_STENCIL_WRITE_MASK,
    };
    VkPipelineDynamicStateCreateInfo dynamic_state;
    memset(&dynamic_state, 0, sizeof(dynamic_state));
    dynamic_state.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic_state.dynamicStateCount = (uint32_t) (sizeof(kDynamicStates) / sizeof(kDynamicStates[0]));
    dynamic_state.pDynamicStates = kDynamicStates;

    VkPipelineRenderingCreateInfo rendering_info;
    memset(&rendering_info, 0, sizeof(rendering_info));
    rendering_info.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering_info.colorAttachmentCount = 1;
    rendering_info.pColorAttachmentFormats = &color_format;
    rendering_info.depthAttachmentFormat = kDepthFormat;
    rendering_info.stencilAttachmentFormat = kDepthFormat;

    VkGraphicsPipelineCreateInfo pipeline_info;
    memset(&pipeline_info, 0, sizeof(pipeline_info));
    pipeline_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline_info.pNext = &rendering_info;
    pipeline_info.stageCount = 2;
    pipeline_info.pStages = stages;
    pipeline_info.pVertexInputState = &vertex_input;
    pipeline_info.pInputAssemblyState = &input_assembly;
    pipeline_info.pViewportState = &viewport_state;
    pipeline_info.pRasterizationState = &rasterizer;
    pipeline_info.pMultisampleState = &multisample;
    pipeline_info.pDepthStencilState = &depth_stencil;
    pipeline_info.pColorBlendState = &color_blend;
    pipeline_info.pDynamicState = &dynamic_state;
    pipeline_info.layout = g_pipeline_layout;

    VkPipeline pipeline = VK_NULL_HANDLE;
    const VkResult result = vkCreateGraphicsPipelines(g_device, VK_NULL_HANDLE, 1, &pipeline_info, NULL, &pipeline);
    if (!vk_check(result, "create graphics pipeline")) return VK_NULL_HANDLE;
    if (g_pipeline_count < 32) {
        vk_logf("siglus_switch: vk pipeline %s+%s fmt=%d blend=%d depth=%d stencil=%d cull=%d",
                vs->name, fs->name, (int) color_format, d->blend_enable, d->depth_test,
                d->stencil_enable, d->cull_mode);
    }
    g_pipelines[g_pipeline_count].key = key;
    g_pipelines[g_pipeline_count].pipeline = pipeline;
    g_pipeline_count++;
    return pipeline;
}

/* ---- init -------------------------------------------------------------- */

static bool create_swapchain(void) {
    VkSurfaceCapabilitiesKHR caps;
    if (!vk_check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_phys, g_surface, &caps), "surface caps"))
        return false;
    uint32_t format_count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(g_phys, g_surface, &format_count, NULL);
    if (format_count == 0) {
        vk_logf("siglus_switch: vk surface has no formats");
        return false;
    }
    VkSurfaceFormatKHR formats[16];
    if (format_count > 16) format_count = 16;
    vkGetPhysicalDeviceSurfaceFormatsKHR(g_phys, g_surface, &format_count, formats);
    g_swap_format = VK_FORMAT_B8G8R8A8_UNORM;
    VkColorSpaceKHR color_space = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    for (uint32_t i = 0; i < format_count; ++i) {
        if (formats[i].format == VK_FORMAT_B8G8R8A8_UNORM || formats[i].format == VK_FORMAT_R8G8B8A8_UNORM) {
            g_swap_format = formats[i].format;
            color_space = formats[i].colorSpace;
            break;
        }
    }
    VkExtent2D extent;
    if (caps.currentExtent.width != 0xFFFFFFFF) {
        extent = caps.currentExtent;
    } else {
        extent.width = DisplayWidth;
        extent.height = DisplayHeight;
        if (extent.width > caps.maxImageExtent.width) extent.width = caps.maxImageExtent.width;
        if (extent.height > caps.maxImageExtent.height) extent.height = caps.maxImageExtent.height;
        if (extent.width < caps.minImageExtent.width) extent.width = caps.minImageExtent.width;
        if (extent.height < caps.minImageExtent.height) extent.height = caps.minImageExtent.height;
    }
    g_swap_extent = extent;
    VkSurfaceTransformFlagBitsKHR transform = caps.currentTransform;
    if (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    uint32_t image_count = caps.minImageCount > 3 ? caps.minImageCount : 3;
    if (caps.maxImageCount > 0 && image_count > caps.maxImageCount) image_count = caps.maxImageCount;
    if (image_count > MaxSwapImages) image_count = MaxSwapImages;

    VkSwapchainCreateInfoKHR info;
    memset(&info, 0, sizeof(info));
    info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    info.surface = g_surface;
    info.minImageCount = image_count;
    info.imageFormat = g_swap_format;
    info.imageColorSpace = color_space;
    info.imageExtent = extent;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = transform;
    info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    info.clipped = VK_TRUE;
    if (!vk_check(vkCreateSwapchainKHR(g_device, &info, NULL, &g_swapchain), "create swapchain")) return false;
    vkGetSwapchainImagesKHR(g_device, g_swapchain, &g_swap_count, NULL);
    if (g_swap_count > MaxSwapImages) g_swap_count = MaxSwapImages;
    vkGetSwapchainImagesKHR(g_device, g_swapchain, &g_swap_count, g_swap_images);
    for (uint32_t i = 0; i < g_swap_count; ++i) {
        g_swap_views[i] = create_image_view(g_swap_images[i], g_swap_format, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
        VkSemaphoreCreateInfo sem;
        memset(&sem, 0, sizeof(sem));
        sem.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        if (!vk_check(vkCreateSemaphore(g_device, &sem, NULL, &g_render_done[i]), "create semaphore"))
            return false;
    }
    /* Display depth-stencil (1280x720), the same target the deko3d layer has. */
    VkImage depth;
    VkDeviceMemory depth_memory;
    if (!create_image_2d(DisplayWidth, DisplayHeight, 1, kDepthFormat,
                         VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, &depth, &depth_memory)) {
        return false;
    }
    g_swap_depth_image = depth;
    g_swap_depth_memory = depth_memory;
    g_swap_depth_ready = false;
    g_swap_depth_view = create_image_view(depth, kDepthFormat, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
                                          0, 1);
    if (g_swap_depth_view == VK_NULL_HANDLE) return false;
    vk_logf("siglus_switch: vk swapchain %ux%u fmt=%d images=%u", extent.width, extent.height,
            (int) g_swap_format, g_swap_count);
    return true;
}

static bool create_descriptor_layout(void) {
    VkDescriptorSetLayoutBinding bindings[18];
    memset(bindings, 0, sizeof(bindings));
    uint32_t count = 0;
    for (uint32_t unit = 0; unit < SiglusGpuMaxTextureUnits; ++unit) {
        const uint32_t tex = kTextureBindings[unit];
        bindings[count].binding = tex;
        bindings[count].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        bindings[count].descriptorCount = 1;
        bindings[count].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        count++;
        bindings[count].binding = tex + 1;
        bindings[count].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        bindings[count].descriptorCount = 1;
        bindings[count].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        count++;
    }
    bindings[count].binding = 12;
    bindings[count].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[count].descriptorCount = 1;
    bindings[count].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    count++;
    bindings[count].binding = 13;
    bindings[count].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[count].descriptorCount = 1;
    bindings[count].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    count++;
    VkDescriptorSetLayoutCreateInfo layout_info;
    memset(&layout_info, 0, sizeof(layout_info));
    layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout_info.bindingCount = count;
    layout_info.pBindings = bindings;
    if (!vk_check(vkCreateDescriptorSetLayout(g_device, &layout_info, NULL, &g_desc_layout), "descriptor layout"))
        return false;
    VkPipelineLayoutCreateInfo pipeline_layout;
    memset(&pipeline_layout, 0, sizeof(pipeline_layout));
    pipeline_layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipeline_layout.setLayoutCount = 1;
    pipeline_layout.pSetLayouts = &g_desc_layout;
    return vk_check(vkCreatePipelineLayout(g_device, &pipeline_layout, NULL, &g_pipeline_layout), "pipeline layout");
}

static bool create_samplers(void) {
    for (int i = 0; i < SiglusGpuSamplerCount; ++i) {
        VkSamplerCreateInfo info;
        memset(&info, 0, sizeof(info));
        info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        const bool linear = (i == SiglusGpuSampler_Linear);
        info.magFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        info.minFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        info.mipmapMode = linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
        info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        info.minLod = 0.0f;
        info.maxLod = 1000.0f;
        if (!vk_check(vkCreateSampler(g_device, &info, NULL, &g_samplers[i]), "create sampler")) return false;
    }
    return true;
}

static bool create_white_texture(void) {
    if (!create_image_2d(1, 1, 1, VK_FORMAT_R8G8B8A8_UNORM,
                         VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                         &g_white_image, &g_white_memory)) {
        return false;
    }
    VkBuffer staging;
    VkDeviceMemory staging_memory;
    uint8_t* mapped = NULL;
    if (!create_buffer(16, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &staging, &staging_memory, &mapped)) {
        return false;
    }
    memset(mapped, 255, 4);
    VkCommandBuffer cmd;
    VkCommandBufferAllocateInfo alloc;
    memset(&alloc, 0, sizeof(alloc));
    alloc.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    alloc.commandPool = g_oneshot_pool;
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc.commandBufferCount = 1;
    if (!vk_check(vkAllocateCommandBuffers(g_device, &alloc, &cmd), "alloc white cmd")) return false;
    VkCommandBufferBeginInfo begin;
    memset(&begin, 0, sizeof(begin));
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &begin);
    cmd_transition(cmd, g_white_image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_IMAGE_ASPECT_COLOR_BIT);
    VkBufferImageCopy region;
    memset(&region, 0, sizeof(region));
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent.width = 1;
    region.imageExtent.height = 1;
    region.imageExtent.depth = 1;
    vkCmdCopyBufferToImage(cmd, staging, g_white_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    cmd_transition(cmd, g_white_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
    vkEndCommandBuffer(cmd);
    VkSubmitInfo submit;
    memset(&submit, 0, sizeof(submit));
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    vkQueueSubmit(g_queue, 1, &submit, VK_NULL_HANDLE);
    vkQueueWaitIdle(g_queue);
    vkFreeCommandBuffers(g_device, g_oneshot_pool, 1, &cmd);
    vkDestroyBuffer(g_device, staging, NULL);
    vkFreeMemory(g_device, staging_memory, NULL);
    g_white_view = create_image_view(g_white_image, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    return g_white_view != VK_NULL_HANDLE;
}

static bool create_device_resources(void) {
    /* descriptor pool + ring + command pool per frame slot */
    for (unsigned i = 0; i < FrameSlots; ++i) {
        FrameSlot* slot = &g_slots[i];
        VkCommandPoolCreateInfo pool_info;
        memset(&pool_info, 0, sizeof(pool_info));
        pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool_info.queueFamilyIndex = g_queue_family;
        if (!vk_check(vkCreateCommandPool(g_device, &pool_info, NULL, &slot->pool), "command pool")) return false;
        VkCommandBufferAllocateInfo cmd_alloc;
        memset(&cmd_alloc, 0, sizeof(cmd_alloc));
        cmd_alloc.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cmd_alloc.commandPool = slot->pool;
        cmd_alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cmd_alloc.commandBufferCount = 1;
        if (!vk_check(vkAllocateCommandBuffers(g_device, &cmd_alloc, &slot->cmd), "command buffer")) return false;
        VkFenceCreateInfo fence_info;
        memset(&fence_info, 0, sizeof(fence_info));
        fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        if (!vk_check(vkCreateFence(g_device, &fence_info, NULL, &slot->fence), "create fence")) return false;
        VkSemaphoreCreateInfo sem_info;
        memset(&sem_info, 0, sizeof(sem_info));
        sem_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        if (!vk_check(vkCreateSemaphore(g_device, &sem_info, NULL, &slot->acquire_sem), "create acquire sem"))
            return false;

        VkDescriptorPoolSize sizes[3];
        sizes[0].type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        sizes[0].descriptorCount = SetsPerFrame * SiglusGpuMaxTextureUnits;
        sizes[1].type = VK_DESCRIPTOR_TYPE_SAMPLER;
        sizes[1].descriptorCount = SetsPerFrame * SiglusGpuMaxTextureUnits;
        sizes[2].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        sizes[2].descriptorCount = SetsPerFrame * 2;
        VkDescriptorPoolCreateInfo dpi;
        memset(&dpi, 0, sizeof(dpi));
        dpi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        dpi.maxSets = SetsPerFrame;
        dpi.poolSizeCount = 3;
        dpi.pPoolSizes = sizes;
        if (!vk_check(vkCreateDescriptorPool(g_device, &dpi, NULL, &slot->desc_pool), "descriptor pool"))
            return false;
        if (!create_buffer(RingSize, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
                                          VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                           &slot->ring, &slot->ring_memory, &slot->ring_ptr)) {
            return false;
        }
        slot->ring_used = 0;
    }
    VkCommandPoolCreateInfo oneshot;
    memset(&oneshot, 0, sizeof(oneshot));
    oneshot.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    oneshot.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    oneshot.queueFamilyIndex = g_queue_family;
    return vk_check(vkCreateCommandPool(g_device, &oneshot, NULL, &g_oneshot_pool), "oneshot pool");
}

void siglus_vk_init(void) {
    g_init_failed = false;
    Result rc = nwindowSetDimensions(nwindowGetDefault(), DisplayWidth, DisplayHeight);
    vk_logf("siglus_switch: vk prepare: nwindowSetDimensions -> 0x%x", (unsigned) rc);

    VkApplicationInfo app;
    memset(&app, 0, sizeof(app));
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "siglus_switch";
    app.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    app.pEngineName = "siglus_switch";
    app.engineVersion = VK_MAKE_VERSION(1, 0, 0);
    app.apiVersion = VK_API_VERSION_1_3;
    const char* instance_exts[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_NN_VI_SURFACE_EXTENSION_NAME};
    VkInstanceCreateInfo instance_info;
    memset(&instance_info, 0, sizeof(instance_info));
    instance_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instance_info.pApplicationInfo = &app;
    instance_info.enabledExtensionCount = 2;
    instance_info.ppEnabledExtensionNames = instance_exts;
    if (!vk_check(vkCreateInstance(&instance_info, NULL, &g_instance), "create instance")) {
        g_init_failed = true;
        return;
    }

    VkViSurfaceCreateInfoNN surface_info;
    memset(&surface_info, 0, sizeof(surface_info));
    surface_info.sType = VK_STRUCTURE_TYPE_VI_SURFACE_CREATE_INFO_NN;
    surface_info.window = nwindowGetDefault();
    if (!vk_check(vkCreateViSurfaceNN(g_instance, &surface_info, NULL, &g_surface), "create vi surface")) {
        g_init_failed = true;
        return;
    }

    uint32_t device_count = 0;
    vkEnumeratePhysicalDevices(g_instance, &device_count, NULL);
    if (device_count == 0) {
        vk_logf("siglus_switch: vk no physical devices");
        g_init_failed = true;
        return;
    }
    VkPhysicalDevice devices[4];
    if (device_count > 4) device_count = 4;
    vkEnumeratePhysicalDevices(g_instance, &device_count, devices);
    g_phys = devices[0];
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(g_phys, &props);
    vk_logf("siglus_switch: vk device %s (api %u.%u.%u)", props.deviceName,
            VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion),
            VK_VERSION_PATCH(props.apiVersion));

    uint32_t family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(g_phys, &family_count, NULL);
    VkQueueFamilyProperties families[8];
    if (family_count > 8) family_count = 8;
    vkGetPhysicalDeviceQueueFamilyProperties(g_phys, &family_count, families);
    int32_t chosen = -1;
    for (uint32_t i = 0; i < family_count; ++i) {
        if (!(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
        VkBool32 present = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(g_phys, i, g_surface, &present);
        if (present) {
            chosen = (int32_t) i;
            break;
        }
    }
    if (chosen < 0) {
        for (uint32_t i = 0; i < family_count; ++i) {
            if (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
                chosen = (int32_t) i;
                break;
            }
        }
    }
    if (chosen < 0) {
        vk_logf("siglus_switch: vk no graphics queue family");
        g_init_failed = true;
        return;
    }
    g_queue_family = (uint32_t) chosen;

    uint32_t ext_count = 0;
    vkEnumerateDeviceExtensionProperties(g_phys, NULL, &ext_count, NULL);
    VkExtensionProperties* exts = (VkExtensionProperties*) calloc(ext_count ? ext_count : 1,
                                                                 sizeof(VkExtensionProperties));
    if (!exts) {
        g_init_failed = true;
        return;
    }
    vkEnumerateDeviceExtensionProperties(g_phys, NULL, &ext_count, exts);
    bool has_swapchain = false, has_dynamic_rendering = false;
    char ext_summary[300];
    size_t summary_len = 0;
    ext_summary[0] = 0;
    for (uint32_t i = 0; i < ext_count; ++i) {
        if (strcmp(exts[i].extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0) has_swapchain = true;
        if (strcmp(exts[i].extensionName, VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME) == 0) has_dynamic_rendering = true;
        if (strstr(exts[i].extensionName, "swap") || strstr(exts[i].extensionName, "surface") ||
            strstr(exts[i].extensionName, "display")) {
            if (summary_len + strlen(exts[i].extensionName) + 2 < sizeof(ext_summary)) {
                if (summary_len) ext_summary[summary_len++] = ',';
                strcpy(ext_summary + summary_len, exts[i].extensionName);
                summary_len += strlen(exts[i].extensionName);
            }
        }
    }
    vk_logf("siglus_switch: vk device extensions=%u surface-like=[%s]", ext_count, ext_summary);
    free(exts);
    if (!has_swapchain || !has_dynamic_rendering) {
        vk_logf("siglus_switch: vk missing extensions (swapchain=%d dynamic_rendering=%d)",
                has_swapchain ? 1 : 0, has_dynamic_rendering ? 1 : 0);
        g_init_failed = true;
        return;
    }

    const char* device_exts[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME, VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME};
    VkPhysicalDeviceDynamicRenderingFeatures dyn_features;
    memset(&dyn_features, 0, sizeof(dyn_features));
    dyn_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
    dyn_features.dynamicRendering = VK_TRUE;
    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queue_info;
    memset(&queue_info, 0, sizeof(queue_info));
    queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue_info.queueFamilyIndex = g_queue_family;
    queue_info.queueCount = 1;
    queue_info.pQueuePriorities = &priority;
    VkDeviceCreateInfo device_info;
    memset(&device_info, 0, sizeof(device_info));
    device_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    device_info.pNext = &dyn_features;
    device_info.queueCreateInfoCount = 1;
    device_info.pQueueCreateInfos = &queue_info;
    device_info.enabledExtensionCount = 2;
    device_info.ppEnabledExtensionNames = device_exts;
    if (!vk_check(vkCreateDevice(g_phys, &device_info, NULL, &g_device), "create device")) {
        g_init_failed = true;
        return;
    }
    vkGetDeviceQueue(g_device, g_queue_family, 0, &g_queue);

    VkPhysicalDeviceProperties dev_props;
    vkGetPhysicalDeviceProperties(g_phys, &dev_props);
    g_min_ubo_align = dev_props.limits.minUniformBufferOffsetAlignment;
    if (g_min_ubo_align < 16) g_min_ubo_align = 16;

    if (!create_swapchain()) { g_init_failed = true; return; }
    if (!create_descriptor_layout()) { g_init_failed = true; return; }
    if (!create_samplers()) { g_init_failed = true; return; }
    if (!create_device_resources()) { g_init_failed = true; return; }
    if (!create_white_texture()) { g_init_failed = true; return; }
    vk_logf("siglus_switch: gpu ready (vulkan)");
}

void siglus_vk_exit(void) {
    if (!g_device) return;
    vkDeviceWaitIdle(g_device);
    for (int32_t i = 0; i < MaxTextures; ++i) {
        if (g_textures[i].used) destroy_texture_now(&g_textures[i]);
    }
    for (unsigned i = 0; i < FrameSlots; ++i) {
        FrameSlot* slot = &g_slots[i];
        slot->deferred_count = 0;
        for (uint32_t b = 0; b < slot->temp_buffer_count; ++b) {
            if (slot->temp_buffers[b]) vkDestroyBuffer(g_device, slot->temp_buffers[b], NULL);
            if (slot->temp_memories[b]) vkFreeMemory(g_device, slot->temp_memories[b], NULL);
        }
        slot->temp_buffer_count = 0;
        if (slot->pool) vkDestroyCommandPool(g_device, slot->pool, NULL);
        slot->pool = VK_NULL_HANDLE;
        slot->cmd = VK_NULL_HANDLE;
        if (slot->fence) vkDestroyFence(g_device, slot->fence, NULL);
        slot->fence = VK_NULL_HANDLE;
        if (slot->acquire_sem) vkDestroySemaphore(g_device, slot->acquire_sem, NULL);
        slot->acquire_sem = VK_NULL_HANDLE;
        if (slot->desc_pool) vkDestroyDescriptorPool(g_device, slot->desc_pool, NULL);
        slot->desc_pool = VK_NULL_HANDLE;
        if (slot->ring) {
            if (slot->ring_ptr) vkUnmapMemory(g_device, slot->ring_memory);
            vkDestroyBuffer(g_device, slot->ring, NULL);
        }
        if (slot->ring_memory) vkFreeMemory(g_device, slot->ring_memory, NULL);
        slot->ring = VK_NULL_HANDLE;
        slot->ring_memory = VK_NULL_HANDLE;
        slot->ring_ptr = NULL;
    }
    for (uint32_t i = 0; i < g_pipeline_count; ++i) {
        if (g_pipelines[i].pipeline) vkDestroyPipeline(g_device, g_pipelines[i].pipeline, NULL);
    }
    g_pipeline_count = 0;
    for (uint32_t i = 0; i < g_program_count; ++i) {
        if (g_programs[i].module) vkDestroyShaderModule(g_device, g_programs[i].module, NULL);
    }
    g_program_count = 0;
    for (int i = 0; i < SiglusGpuSamplerCount; ++i) {
        if (g_samplers[i]) vkDestroySampler(g_device, g_samplers[i], NULL);
        g_samplers[i] = VK_NULL_HANDLE;
    }
    if (g_white_view) vkDestroyImageView(g_device, g_white_view, NULL);
    if (g_white_image) vkDestroyImage(g_device, g_white_image, NULL);
    if (g_white_memory) vkFreeMemory(g_device, g_white_memory, NULL);
    g_white_view = VK_NULL_HANDLE;
    g_white_image = VK_NULL_HANDLE;
    g_white_memory = VK_NULL_HANDLE;
    if (g_oneshot_pool) vkDestroyCommandPool(g_device, g_oneshot_pool, NULL);
    g_oneshot_pool = VK_NULL_HANDLE;
    if (g_pipeline_layout) vkDestroyPipelineLayout(g_device, g_pipeline_layout, NULL);
    if (g_desc_layout) vkDestroyDescriptorSetLayout(g_device, g_desc_layout, NULL);
    g_pipeline_layout = VK_NULL_HANDLE;
    g_desc_layout = VK_NULL_HANDLE;
    for (uint32_t i = 0; i < g_swap_count && i < MaxSwapImages; ++i) {
        if (g_render_done[i]) vkDestroySemaphore(g_device, g_render_done[i], NULL);
        g_render_done[i] = VK_NULL_HANDLE;
        if (g_swap_views[i]) vkDestroyImageView(g_device, g_swap_views[i], NULL);
        g_swap_views[i] = VK_NULL_HANDLE;
        g_swap_images[i] = VK_NULL_HANDLE;
    }
    if (g_swapchain) vkDestroySwapchainKHR(g_device, g_swapchain, NULL);
    g_swapchain = VK_NULL_HANDLE;
    nwindowReleaseBuffers(nwindowGetDefault());
    if (g_swap_depth_view) vkDestroyImageView(g_device, g_swap_depth_view, NULL);
    if (g_swap_depth_image) vkDestroyImage(g_device, g_swap_depth_image, NULL);
    if (g_swap_depth_memory) vkFreeMemory(g_device, g_swap_depth_memory, NULL);
    g_swap_depth_view = VK_NULL_HANDLE;
    g_swap_depth_image = VK_NULL_HANDLE;
    g_swap_depth_memory = VK_NULL_HANDLE;
    if (g_surface) vkDestroySurfaceKHR(g_instance, g_surface, NULL);
    g_surface = VK_NULL_HANDLE;
    vkDestroyDevice(g_device, NULL);
    g_device = VK_NULL_HANDLE;
    if (g_instance) vkDestroyInstance(g_instance, NULL);
    g_instance = VK_NULL_HANDLE;
}

uint32_t siglus_vk_display_width(void) { return DisplayWidth; }
uint32_t siglus_vk_display_height(void) { return DisplayHeight; }

/* ---- programs ---------------------------------------------------------- */

uint32_t siglus_vk_program(const char* name) {
    for (uint32_t i = 0; i < g_program_count; ++i) {
        if (strcmp(g_programs[i].name, name) == 0) return i + 1;
    }
    if (g_program_count >= MaxPrograms || !name) return 0;
    const ProgramDesc* desc = NULL;
    for (size_t i = 0; i < sizeof(kPrograms) / sizeof(kPrograms[0]); ++i) {
        if (strcmp(kPrograms[i].name, name) == 0) {
            desc = &kPrograms[i];
            break;
        }
    }
    if (!desc) {
        vk_logf("siglus_switch: vk unknown program %s", name);
        return 0;
    }
    char path[128];
    snprintf(path, sizeof(path), "romfs:/shaders/%s.spv", name);
    FILE* file = fopen(path, "rb");
    if (!file) {
        vk_logf("siglus_switch: vk missing shader %s", path);
        return 0;
    }
    fseek(file, 0, SEEK_END);
    const long length = ftell(file);
    rewind(file);
    if (length <= 0 || (length % 4) != 0 || length > 1024 * 1024) {
        fclose(file);
        vk_logf("siglus_switch: vk bad shader size %ld (%s)", length, name);
        return 0;
    }
    uint32_t* code = (uint32_t*) malloc((size_t) length);
    if (!code) {
        fclose(file);
        return 0;
    }
    const size_t got = fread(code, 1, (size_t) length, file);
    fclose(file);
    if ((long) got != length) {
        free(code);
        return 0;
    }
    VkShaderModuleCreateInfo module_info;
    memset(&module_info, 0, sizeof(module_info));
    module_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    module_info.codeSize = (size_t) length;
    module_info.pCode = code;
    VkShaderModule module = VK_NULL_HANDLE;
    VkResult result = vkCreateShaderModule(g_device, &module_info, NULL, &module);
    free(code);
    if (!vk_check(result, "create shader module")) return 0;
    Program* program = &g_programs[g_program_count];
    program->module = module;
    program->stage = desc->stage;
    program->entry = desc->entry;
    snprintf(program->name, sizeof(program->name), "%s", name);
    return ++g_program_count;
}

/* ---- textures ---------------------------------------------------------- */

int32_t siglus_vk_texture_create(uint32_t width, uint32_t height, uint32_t mip_levels, uint32_t flags) {
    if (g_init_failed || width == 0 || height == 0 || mip_levels == 0 || mip_levels > MaxLevels) return -1;
    int32_t id = -1;
    for (int32_t i = 0; i < MaxTextures; ++i) {
        if (!g_textures[i].used) {
            id = i;
            break;
        }
    }
    if (id < 0) {
        vk_logf("siglus_switch: vk texture slots exhausted");
        return -1;
    }
    Texture* t = &g_textures[id];
    memset(t, 0, sizeof(*t));
    t->used = true;
    t->width = width;
    t->height = height;
    t->mip_levels = mip_levels;
    t->render_target = (flags & SiglusGpuTexture_RenderTarget) != 0;
    VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                              VK_IMAGE_USAGE_SAMPLED_BIT;
    if (t->render_target) usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (!create_image_2d(width, height, mip_levels, VK_FORMAT_R8G8B8A8_UNORM, usage, &t->image, &t->memory)) {
        memset(t, 0, sizeof(*t));
        return -1;
    }
    t->view = create_image_view(t->image, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, 0, mip_levels);
    if (t->view == VK_NULL_HANDLE) {
        destroy_texture_now(t);
        memset(t, 0, sizeof(*t));
        return -1;
    }
    for (uint32_t level = 0; level < mip_levels; ++level) {
        t->level_views[level] = create_image_view(t->image, VK_FORMAT_R8G8B8A8_UNORM,
                                                  VK_IMAGE_ASPECT_COLOR_BIT, level, 1);
    }
    t->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (t->render_target) {
        if (!create_image_2d(width, height, 1, kDepthFormat, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                             &t->depth_image, &t->depth_memory)) {
            destroy_texture_now(t);
            memset(t, 0, sizeof(*t));
            return -1;
        }
        t->depth_view = create_image_view(t->depth_image, kDepthFormat,
                                          VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1);
        t->depth_ready = false;
    }
    return id;
}

void siglus_vk_texture_upload(int32_t id, uint32_t level, const uint8_t* rgba, uint32_t width,
                              uint32_t height) {
    if (g_init_failed || !g_recording || id < 0 || id >= MaxTextures || !g_textures[id].used) return;
    Texture* t = &g_textures[id];
    if (level >= t->mip_levels || !rgba || width == 0 || height == 0) return;
    const uint32_t size = width * height * 4;
    uint32_t offset = ring_alloc(size, 16);
    VkBuffer source = g_current->ring;
    VkDeviceMemory temp_memory = VK_NULL_HANDLE;
    bool temporary = false;
    if (offset != UINT32_MAX) {
        memcpy(g_current->ring_ptr + offset, rgba, size);
    } else {
        /* Frame ring exhausted (a big texture or a multi-texture load
         * burst): stage this upload in its own buffer instead of silently
         * dropping the texture. */
        offset = 0;
        uint8_t* mapped = NULL;
        if (!create_buffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                           &source, &temp_memory, &mapped)) {
            return;
        }
        memcpy(mapped, rgba, size);
        vkUnmapMemory(g_device, temp_memory);
        temporary = true;
    }
    const bool pass_was_active = g_pass_active;
    const int32_t active_target = g_pass_target;
    if (pass_was_active) end_pass();
    VkCommandBuffer cmd = g_current->cmd;
    if (t->layout != VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        cmd_transition(cmd, t->image, t->layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       VK_IMAGE_ASPECT_COLOR_BIT);
        t->layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    }
    VkBufferImageCopy region;
    memset(&region, 0, sizeof(region));
    region.bufferOffset = offset;
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.mipLevel = level;
    region.imageSubresource.baseArrayLayer = 0;
    region.imageSubresource.layerCount = 1;
    region.imageOffset.x = 0;
    region.imageOffset.y = 0;
    region.imageOffset.z = 0;
    region.imageExtent.width = width;
    region.imageExtent.height = height;
    region.imageExtent.depth = 1;
    vkCmdCopyBufferToImage(cmd, source, t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    if (temporary) {
        FrameSlot* slot = &g_slots[g_frame_number % FrameSlots];
        if (slot->temp_buffer_count < MaxTempBuffers) {
            slot->temp_buffers[slot->temp_buffer_count] = source;
            slot->temp_memories[slot->temp_buffer_count] = temp_memory;
            slot->temp_buffer_count++;
        } else {
            /* Cannot free before the command buffer is submitted; leak. */
            static bool logged_temp;
            if (!logged_temp) {
                logged_temp = true;
                vk_logf("siglus_switch: vk temp upload buffer list full");
            }
        }
    }
    cmd_transition(cmd, t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
    t->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    if (pass_was_active) {
        /* Reopen the pass that was active before the upload (LOAD keeps it). */
        g_pass_active = false;
        g_pass_target = active_target;
        resume_pass();
    }
}

void siglus_vk_texture_destroy(int32_t id) {
    if (id < 0 || id >= MaxTextures || !g_textures[id].used) return;
    defer_texture(id);
}

bool siglus_vk_texture_read(int32_t id, uint8_t* rgba) {
    if (g_init_failed || !g_recording || id < 0 || id >= MaxTextures || !g_textures[id].used || !rgba) return false;
    Texture* t = &g_textures[id];
    const uint32_t size = t->width * t->height * 4;
    const int32_t active_target = g_pass_active ? g_pass_target : -2;
    const bool pass_active = g_pass_active;
    if (pass_active) end_pass();

    /* Finish the commands recorded so far so the target is complete. */
    if (!g_current->cmd) return false;
    if (!submit_recorded(true, VK_NULL_HANDLE, false, 0)) return false;
    vkQueueWaitIdle(g_queue);

    VkBuffer staging;
    VkDeviceMemory staging_memory;
    uint8_t* mapped = NULL;
    if (!create_buffer(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &staging, &staging_memory, &mapped)) {
        return false;
    }
    VkCommandBuffer cmd;
    VkCommandBufferAllocateInfo alloc;
    memset(&alloc, 0, sizeof(alloc));
    alloc.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    alloc.commandPool = g_oneshot_pool;
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc.commandBufferCount = 1;
    if (!vk_check(vkAllocateCommandBuffers(g_device, &alloc, &cmd), "alloc readback cmd")) {
        vkDestroyBuffer(g_device, staging, NULL);
        vkFreeMemory(g_device, staging_memory, NULL);
        return false;
    }
    VkCommandBufferBeginInfo begin;
    memset(&begin, 0, sizeof(begin));
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &begin);
    const VkImageLayout prev = t->layout;
    cmd_transition(cmd, t->image, prev, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
    VkBufferImageCopy region;
    memset(&region, 0, sizeof(region));
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent.width = t->width;
    region.imageExtent.height = t->height;
    region.imageExtent.depth = 1;
    vkCmdCopyImageToBuffer(cmd, t->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, staging, 1, &region);
    cmd_transition(cmd, t->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
    vkEndCommandBuffer(cmd);
    VkSubmitInfo submit;
    memset(&submit, 0, sizeof(submit));
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    vkQueueSubmit(g_queue, 1, &submit, VK_NULL_HANDLE);
    vkQueueWaitIdle(g_queue);
    vkFreeCommandBuffers(g_device, g_oneshot_pool, 1, &cmd);
    memcpy(rgba, mapped, size);
    vkDestroyBuffer(g_device, staging, NULL);
    vkFreeMemory(g_device, staging_memory, NULL);
    t->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    /* Restart recording where the frame left off. */
    vkResetCommandBuffer(g_current->cmd, 0);
    if (!begin_command_buffer()) return false;
    if (pass_active) {
        g_pass_active = false;
        g_pass_target = active_target;
        resume_pass();
    }
    return true;
}

/* ---- frame ------------------------------------------------------------- */

bool siglus_vk_begin_frame(void) {
    if (g_init_failed) return false;
    FrameSlot* slot = &g_slots[g_frame_number % FrameSlots];
    if (slot->fence_pending) {
        const VkResult result = vkWaitForFences(g_device, 1, &slot->fence, VK_TRUE, 1000ULL * 1000 * 1000);
        if (result != VK_SUCCESS) {
            vk_logf("siglus_switch: vk frame fence wait failed (%d)", (int) result);
            return false;
        }
        slot->fence_pending = false;
    }
    release_deferred(slot);
    vkResetDescriptorPool(g_device, slot->desc_pool, 0);
    slot->ring_used = 0;
    g_current = slot;
    g_swap_index = -1;
    g_acquire_pending = false;
    g_pass_active = false;
    g_pass_target = -2;
    g_recording = true;
    g_frame_active = true;
    if (!begin_command_buffer()) {
        g_recording = false;
        return false;
    }
    return true;
}

void siglus_vk_begin_pass(int32_t target, const float* clear_color, bool clear_depth, int32_t clear_stencil) {
    if (g_init_failed || !g_recording) return;
    if (g_pass_active) end_pass();
    if (!begin_rendering_internal(target, clear_color != NULL, clear_color, clear_depth, clear_stencil)) {
        g_pass_target = -2;
        vk_logf("siglus_switch: vk begin pass failed (target=%d)", target);
    }
}

void siglus_vk_clear_stencil(uint8_t value) {
    if (g_init_failed || !g_recording || !g_pass_active) return;
    VkClearAttachment attachment;
    memset(&attachment, 0, sizeof(attachment));
    attachment.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
    attachment.colorAttachment = 0;
    attachment.clearValue.depthStencil.depth = 1.0f;
    attachment.clearValue.depthStencil.stencil = value;
    VkClearRect rect;
    memset(&rect, 0, sizeof(rect));
    rect.rect.offset.x = 0;
    rect.rect.offset.y = 0;
    rect.rect.extent.width = g_pass_width;
    rect.rect.extent.height = g_pass_height;
    rect.layerCount = 1;
    vkCmdClearAttachments(g_current->cmd, 1, &attachment, 1, &rect);
}

void siglus_vk_draw(const SiglusGpuDraw* d) {
    if (g_init_failed || !g_recording || !g_pass_active) return;
    if (!d || d->vertex_count == 0 || d->vertex_program == 0 || d->fragment_program == 0 ||
        d->vertex_program > g_program_count || d->fragment_program > g_program_count) {
        return;
    }
    VkCommandBuffer cmd = g_current->cmd;
    VkPipeline pipeline = get_pipeline(d, g_pass_format);
    if (pipeline == VK_NULL_HANDLE) return;

    VkDescriptorSetAllocateInfo ds_alloc;
    memset(&ds_alloc, 0, sizeof(ds_alloc));
    ds_alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ds_alloc.descriptorPool = g_current->desc_pool;
    ds_alloc.descriptorSetCount = 1;
    ds_alloc.pSetLayouts = &g_desc_layout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (!vk_check(vkAllocateDescriptorSets(g_device, &ds_alloc, &set), "allocate descriptor set")) return;

    VkDescriptorImageInfo images[8];
    VkDescriptorImageInfo samplers[8];
    VkDescriptorBufferInfo buffers[2];
    VkWriteDescriptorSet writes[18];
    memset(images, 0, sizeof(images));
    memset(samplers, 0, sizeof(samplers));
    memset(buffers, 0, sizeof(buffers));
    memset(writes, 0, sizeof(writes));
    uint32_t write_count = 0;

    for (uint32_t unit = 0; unit < SiglusGpuMaxTextureUnits; ++unit) {
        int32_t tex_id = d->textures[unit];
        VkImageView view = g_white_view;
        if (tex_id >= 0 && tex_id < MaxTextures && g_textures[tex_id].used) {
            view = g_textures[tex_id].view;
        }
        images[unit].sampler = VK_NULL_HANDLE;
        images[unit].imageView = view;
        images[unit].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        const uint32_t tex_binding = kTextureBindings[unit];
        writes[write_count].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[write_count].dstSet = set;
        writes[write_count].dstBinding = tex_binding;
        writes[write_count].descriptorCount = 1;
        writes[write_count].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        writes[write_count].pImageInfo = &images[unit];
        write_count++;

        const uint32_t sampler_id = d->samplers[unit] < SiglusGpuSamplerCount ? d->samplers[unit] : 0;
        samplers[unit].sampler = g_samplers[sampler_id];
        samplers[unit].imageView = VK_NULL_HANDLE;
        samplers[unit].imageLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        writes[write_count].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[write_count].dstSet = set;
        writes[write_count].dstBinding = tex_binding + 1;
        writes[write_count].descriptorCount = 1;
        writes[write_count].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        writes[write_count].pImageInfo = &samplers[unit];
        write_count++;
    }

    /* binding 12: VsUniform / WipeUniform (vertex and fragment share it and
     * receive identical bytes in every draw, except copy() which only sets
     * the fragment slot). */
    for (int i = 0; i < 2; ++i) {
        const SiglusGpuUniform* u = NULL;
        if (i == 0) {
            if (d->vertex_uniforms[0].data && d->vertex_uniforms[0].size) u = &d->vertex_uniforms[0];
            else if (d->fragment_uniforms[0].data && d->fragment_uniforms[0].size) u = &d->fragment_uniforms[0];
        } else {
            if (d->vertex_uniforms[1].data && d->vertex_uniforms[1].size) u = &d->vertex_uniforms[1];
            else if (d->fragment_uniforms[1].data && d->fragment_uniforms[1].size) u = &d->fragment_uniforms[1];
        }
        uint32_t size = u ? u->size : DummyUniformSize;
        if (u && size > 4096) size = 4096;
        const uint32_t aligned = (size + g_min_ubo_align - 1) / g_min_ubo_align * g_min_ubo_align;
        const uint32_t offset = ring_alloc(aligned, g_min_ubo_align);
        if (offset == UINT32_MAX) return;
        if (u) memcpy(g_current->ring_ptr + offset, u->data, size);
        else memset(g_current->ring_ptr + offset, 0, aligned);
        buffers[i].buffer = g_current->ring;
        buffers[i].offset = offset;
        buffers[i].range = size < aligned ? aligned : size;
        writes[write_count].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[write_count].dstSet = set;
        writes[write_count].dstBinding = (uint32_t) (12 + i);
        writes[write_count].descriptorCount = 1;
        writes[write_count].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[write_count].pBufferInfo = &buffers[i];
        write_count++;
    }
    vkUpdateDescriptorSets(g_device, write_count, writes, 0, NULL);

    const uint32_t vertex_bytes = d->vertex_count * (d->stride ? d->stride : 4);
    const uint32_t vertex_offset = ring_alloc(vertex_bytes, 16);
    if (vertex_offset == UINT32_MAX) return;
    if (d->vertices) memcpy(g_current->ring_ptr + vertex_offset, d->vertices, vertex_bytes);
    else memset(g_current->ring_ptr + vertex_offset, 0, vertex_bytes);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pipeline_layout, 0, 1, &set, 0, NULL);
    const VkDeviceSize vb_offset = vertex_offset;
    vkCmdBindVertexBuffers(cmd, 0, 1, &g_current->ring, &vb_offset);

    /* Same viewport convention as the deko3d layer: the shared shaders and
     * render_plan already produce the Y orientation both backends expect, so
     * adding Vulkan's own Y flip here mirrors the picture vertically. */
    VkViewport viewport;
    viewport.x = d->viewport[0];
    viewport.y = d->viewport[1];
    viewport.width = d->viewport[2];
    viewport.height = d->viewport[3];
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    VkRect2D scissor;
    scissor.offset.x = d->scissor[0] < 0 ? 0 : d->scissor[0];
    scissor.offset.y = d->scissor[1] < 0 ? 0 : d->scissor[1];
    scissor.extent.width = d->scissor[2] < 0 ? 0 : (uint32_t) d->scissor[2];
    scissor.extent.height = d->scissor[3] < 0 ? 0 : (uint32_t) d->scissor[3];
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdSetStencilCompareMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, 0xff);
    vkCmdSetStencilWriteMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, 0xff);
    vkCmdSetStencilReference(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, d->stencil_enable ? d->stencil_ref : 0);
    vkCmdDraw(cmd, d->vertex_count, 1, 0, 0);
}

void siglus_vk_end_frame(bool present) {
    if (g_init_failed || !g_recording) return;
    if (g_pass_active) end_pass();
    if (g_swap_index >= 0) {
        cmd_transition(g_current->cmd, g_swap_images[g_swap_index],
                       VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                       VK_IMAGE_ASPECT_COLOR_BIT);
    }
    const uint32_t swap_index = g_swap_index >= 0 ? (uint32_t) g_swap_index : UINT32_MAX;
    const bool has_swap = swap_index != UINT32_MAX;
    if (!submit_recorded(true, g_current->fence, has_swap, has_swap ? swap_index : 0)) {
        g_recording = false;
        g_frame_active = false;
        g_frame_number++;
        return;
    }
    if (has_swap && present) {
        VkPresentInfoKHR present_info;
        memset(&present_info, 0, sizeof(present_info));
        present_info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        present_info.waitSemaphoreCount = 1;
        present_info.pWaitSemaphores = &g_render_done[swap_index];
        present_info.swapchainCount = 1;
        present_info.pSwapchains = &g_swapchain;
        present_info.pImageIndices = &swap_index;
        VkResult result = vkQueuePresentKHR(g_queue, &present_info);
        if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
            vk_logf("siglus_switch: vk present suboptimal (%d)", (int) result);
        } else {
            vk_check(result, "present");
        }
    }
    g_swap_index = -1;
    g_acquire_pending = false;
    g_recording = false;
    g_frame_active = false;
    g_frame_number++;
}
