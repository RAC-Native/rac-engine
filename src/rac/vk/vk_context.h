#pragma once
// rac/vk/vk_context.h — the Vulkan device context (namespace rac::vk): the instance and device, the frames, the swapchain, the
// targets, buffers, images, pipelines, the read backs, the profiler's GPU side. It draws nothing of its own: a game's renderers
// record into cmd().
// From runtime/vk/vk_context.{h,cpp} of rac3-native-game (1805d9d), the same code apart from names; that one came from
// rac1-native-game, whose own has gone on since: its choice of the GPU and its swapchain's zone are here as options
// (RAC_KNOB_VK_GPU_CHOICE, the profiler's RAC_PROF_ACQUIRE), rac3's M34 .. M58 as RAC_KNOB_VK_PERF (src/rac/vk/CMakeLists.txt).
// The shaders are the game's (init_no_shaders below). (M23 .. M56: rac3-native-game's milestones, its docs/performance.md; the
// files named in the comments, mrp_world_renderer.cpp, gs_draw.cpp ..., are a game's renderers; issue #113 is
// rac1-native-game's.) <PREFIX>: the game's RAC_GAME_ENV_PREFIX (RAC1_, RAC3_ ...).

#include <volk.h>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <chrono>
#include <vector>

struct GLFWwindow;
struct ImDrawData;

namespace rac::platform {
struct FrameShown;  // (rac/platform/frame_wait.h)
}

namespace rac::vk {

constexpr uint32_t kFramesInFlight = 2;

struct GpuBuffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
    void* mapped = nullptr;
};

struct GpuImage {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkImageView depth_view = VK_NULL_HANDLE;  // (a sampled depth-and-stencil image: its depth alone, for sampling it)
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t layers = 1;
    uint32_t mip_levels = 1;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
};

struct RingAlloc {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
    void* ptr = nullptr;
};

struct RenderTarget {
    VkImageView color_view = VK_NULL_HANDLE;
    VkFormat color_format = VK_FORMAT_UNDEFINED;
    VkImageView depth_view = VK_NULL_HANDLE;
    VkFormat depth_format = VK_FORMAT_UNDEFINED;
    VkImageView stencil_view = VK_NULL_HANDLE;
    // (M58) the images of views made by the drawer itself (a layer's, a level's: not a GpuImage's own view), so that a transition of
    // the image is known to cover what was drawn through them
    VkImage color_image = VK_NULL_HANDLE;
    VkImage depth_image = VK_NULL_HANDLE;
    uint32_t width = 0;
    uint32_t height = 0;
    bool local_read = false;
};

struct GraphicsPipelineDesc {
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkShaderModule vs = VK_NULL_HANDLE;
    VkShaderModule fs = VK_NULL_HANDLE;
    VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    std::vector<VkVertexInputBindingDescription> vertex_bindings;
    std::vector<VkVertexInputAttributeDescription> vertex_attribs;
    VkPolygonMode polygon_mode = VK_POLYGON_MODE_FILL;
    VkCullModeFlags cull_mode = VK_CULL_MODE_NONE;
    bool depth_clamp = false;
    bool depth_bias_enable = false;
    float depth_bias_constant = 0.0f;
    float depth_bias_slope = 0.0f;
    bool depth_test = true;
    bool depth_write = true;
    VkCompareOp depth_compare = VK_COMPARE_OP_LESS_OR_EQUAL;
    bool stencil_test = false;
    VkStencilOpState stencil_front{};
    VkStencilOpState stencil_back{};
    bool blend_enable = false;
    VkBlendFactor src_color_blend = VK_BLEND_FACTOR_SRC_ALPHA;
    VkBlendFactor dst_color_blend = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    VkBlendOp color_blend_op = VK_BLEND_OP_ADD;
    VkBlendFactor src_alpha_blend = VK_BLEND_FACTOR_ONE;
    VkBlendFactor dst_alpha_blend = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    VkBlendOp alpha_blend_op = VK_BLEND_OP_ADD;
    VkColorComponentFlags color_write_mask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkFormat color_format = VK_FORMAT_R8G8B8A8_UNORM;
    VkFormat depth_format = VK_FORMAT_UNDEFINED;  // (0 = use depth_stencil_format() when has_depth_attachment is true)
    bool has_depth_attachment = true;
    // (false: made inside a frame, the pipeline takes the formats of the target being drawn into, whatever the fields above
    // say; true: always the fields' - a pipeline made in the middle of a frame for another target, as the occlusion's)
    bool formats_from_desc = false;
    bool has_stencil_attachment = true;
    std::vector<VkDynamicState> extra_dynamic_states;
    uint32_t shading_rate = 1;  // (<PREFIX>RT_RES=2: 2 = one fragment per 2x2 pixels, when the device can; testing)
};

// The window system of a game without GLFW (built with RAC_KNOB_VK_GLFW 0; the GLFW build has no set_window_system): the
// instance's extensions for a surface, the surface, the framebuffer's size in pixels, and whether the window is on Wayland
// (no FIFO when vsync is off: an occluded window blocks it). Given before init; init_window then takes the game's own window.
struct WindowSystem {
    const char* const* (*instance_extensions)(uint32_t* count) = nullptr;
    bool (*create_surface)(VkInstance instance, void* window, VkSurfaceKHR* surface) = nullptr;
    void (*framebuffer_size)(void* window, int* w, int* h) = nullptr;
    bool (*is_wayland)() = nullptr;
};
#if defined(__ANDROID__)
// The game's Android shader variants and presentation pass, installed before init.
struct AndroidShaders {
    const uint32_t* vs;
    size_t vs_size;
    const uint32_t* fs;
    size_t fs_size;
    const uint32_t* (*select)(const uint32_t*, size_t&, bool, bool, bool);
};
void set_android_shaders(AndroidShaders shaders);
bool suspend_surface();
bool resume_surface(GLFWwindow* window);
bool has_dual_src_blend();
#endif
// Why init returned false (init_failure, vk_api.inc)
enum class InitFailure { kNone, kNoShaders, kNoDriver, kNoVulkan13, kNoDevice, kMissing, kOther };
// One of the machine's devices (list_gpus, vk_api.inc)
struct GpuInfo {
    std::string name;
    std::string uuid;  // "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx"
    const char* type;  // "discrete", "integrated", "virtual", "cpu", "other"
};
// (read_image_region_fenced, vk_api.inc)
struct FencedRead {
    GpuBuffer buf{};
    VkFence fence = VK_NULL_HANDLE;
    size_t bytes = 0;
    bool pending = false;
};

// The functions, in rac::vk for everyone but a backend's own .cpp files in a build with two (RAC_VK_BACKEND_NS: that backend's
// namespace): those see their own alone, so that a call with a GpuImage in it never finds rac::vk's forwarding one too.
#if defined(RAC_VK_BACKEND_NS)
namespace RAC_VK_BACKEND_NS {
#include <rac/vk/vk_api.inc>
}  // namespace RAC_VK_BACKEND_NS
#else
#include <rac/vk/vk_api.inc>
inline bool init_window(void* window, bool vsync, bool headless = false) {
    return init(static_cast<GLFWwindow*>(window), vsync, headless);
}
#endif

}  // namespace rac::vk
