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

// Lifecycle
// window: the game's window, an opaque handle passed back to the window system's calls (GLFW's, or the game's WindowSystem
// with RAC_KNOB_VK_GLFW 0: init_window); nullptr or headless: no surface, no swapchain.
bool init(GLFWwindow* window, bool vsync, bool headless = false);
// The window system of a game without GLFW (built with RAC_KNOB_VK_GLFW 0; the GLFW build has no set_window_system): the
// instance's extensions for a surface, the surface, the framebuffer's size in pixels, and whether the window is on Wayland
// (no FIFO when vsync is off: an occluded window blocks it). Given before init; init_window then takes the game's own window.
struct WindowSystem {
    const char* const* (*instance_extensions)(uint32_t* count) = nullptr;
    bool (*create_surface)(VkInstance instance, void* window, VkSurfaceKHR* surface) = nullptr;
    void (*framebuffer_size)(void* window, int* w, int* h) = nullptr;
    bool (*is_wayland)() = nullptr;
};
void set_window_system(const WindowSystem& ws);
inline bool init_window(void* window, bool vsync, bool headless = false) {
    return init(static_cast<GLFWwindow*>(window), vsync, headless);
}
// The game's build has no shaders (no glslc when it was built): called instead of init. The log's line and init's failure
// (InitFailure::kNoShaders) noted as init's own; always false. (The shaders are the game's: the engine cannot see them.)
bool init_no_shaders();
// Why init returned false: the kind (the Renderer row's words) and the English text (the log's [renderer] line). Init checks every
// Vulkan 1.3 device that can show the window, best first (discrete, integrated, others), and takes the first that passes.
// Testing: <PREFIX>VK_FAIL=loader|check|first|lost (the games' docs/vulkan.md#when-vulkan-cannot-start)
enum class InitFailure { kNone, kNoShaders, kNoDriver, kNoVulkan13, kNoDevice, kMissing, kOther };
InitFailure init_failure();
const std::string& init_failure_text();
// The GPU row's side (rac1-native-game's Options > Display > GPU, <PREFIX>GPU; RAC_KNOB_VK_GPU_CHOICE 1 only: a game built
// with 0 has none of these four): the Vulkan devices of the machine, by their name and their UUID
// (VkPhysicalDeviceIDProperties: it stays when an eGPU is re-enumerated at another bus address, and tells two identical
// cards apart), listed with a short-lived instance (no surface, no device) when no context exists; the list is made once.
struct GpuInfo {
    std::string name;
    std::string uuid;  // "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx"
    const char* type;  // "discrete", "integrated", "virtual", "cpu", "other"
};
const std::vector<GpuInfo>& list_gpus();
// The device the renderer runs on, its full name ("" when Vulkan is not running)
std::string device_name();
// The GPU the player chose (name and UUID, from the preferences; both empty: Automatic), read by init: the device is tried first,
// and when it is not there or cannot run the renderer the automatic choice is used, with the reason in the log's [gpu] lines.
// <PREFIX>GPU=<index|name part|auto> overrides it
void set_gpu_choice(const std::string& name, const std::string& uuid);
// The host's hook called once when the device is lost (VK_ERROR_DEVICE_LOST), with where it was seen
void set_device_lost_hook(void (*fn)(const char* where));
void shutdown();
bool is_active();
void wait_idle();
void set_vsync(bool vsync);
// The frame extrapolation's measures (rac1-native-game's orig_main.cpp): with set_frame_timing each frame's GPU time (two timestamps), read when its
// slot comes round again: last_frame_gpu_ms gives the newest one and its frame_number (< 0: none yet); last_fence_wait_ms how
// long begin_frame waited for the slot's fence (the GPU behind). set_force_fifo: the FIFO present mode whatever V-Sync and the
// platform (Wayland too: a hidden window then stops the presents). With VK_KHR_present_id / present_wait (a window, the device
// has them): set_present_feedback numbers the presents, poll_presents (no wait) notes the time each one was found shown,
// take_present_times hands those times over (in order; a present replaced before it was shown is found with the one after it)
void set_frame_timing(bool on);
double last_frame_gpu_ms(uint64_t* frame = nullptr);
double last_fence_wait_ms();
void set_force_fifo(bool on);
bool present_feedback_supported();
void set_present_feedback(bool on);
void poll_presents();
void take_present_times(std::vector<std::chrono::steady_clock::time_point>& out);

// Frame boundaries
void begin_frame(int win_w, int win_h, float clear_r, float clear_g, float clear_b, float clear_a = 1.0f);
// A frame that is not shown: a split screen's view. It is submitted as any frame (a slot of its own: what the drawers keep per
// frame is not shared with the next view's), with no swapchain image and no present, and drawn on colour and depth images of its
// own size (main_color_image() and main_depth_image() until the next begin_frame), so views of another size than the window
// make no image again each time. Its picture is for the game to copy, before the next begin
void begin_view_frame(int w, int h, float clear_r, float clear_g, float clear_b, float clear_a = 1.0f);
void render_imgui(ImDrawData* draw_data);  // (not with RAC_KNOB_VK_IMGUI 0)
void end_frame();
void flush_cmd();
// (M36) the frame's commands so far submitted without a wait, the recording continued in a new command buffer (vk::cmd() changes;
// the bindings are lost: only where the drawers bind again)
void submit_split();
// `fn`'s commands run and waited for (between frames after the upload batch's, in the same submit; inside a frame as flush_cmd)
void submit_immediate(const std::function<void(VkCommandBuffer)>& fn);
// `record`'s commands in a submit of their own, waited for (inside a frame: the frame's commands before them submitted first,
// as flush_cmd), and their time on the GPU in ms by two timestamps; < 0 when the device has none (issue #113: the tfrag
// compute's first dispatches of a level timed)
double timed_submit(const std::function<void(VkCommandBuffer)>& record);

// What the device can do (init's check: GitHub issue #113)
bool has_float64();             // shaderFloat64: the tfrag compute shader's doubles
bool has_vertex_stores();       // (M34) vertexPipelineStoresAndAtomics: the casters' kept vertices (mrp_world_renderer.cpp)
bool has_color_write_enable();  // (M44) VK_EXT_color_write_enable enabled (<PREFIX>PERF_WORLD_DYN, mrp_world_renderer.cpp draw_batch)
bool has_post_storage();        // (M50) R8G8B8A8_UNORM + R8_UNORM optimal storage images (<PREFIX>PERF_POST_FAST, mrp_lighting.cpp)
bool has_draw_indirect_count(); // (M51) Vulkan 1.2 drawIndirectCount (<PREFIX>PERF_CASTER_OPT, mrp_world_renderer.cpp)
bool has_local_read();          // (M51) VK_KHR_dynamic_rendering_local_read (<PREFIX>PERF_DATE_LOCAL_READ, gs_draw.cpp)
bool has_compression_control(); // (M57) VK_EXT_image_compression_control: create_image_uncompressed makes what it says
uint32_t vendor_id();           // (M57) the device's PCI vendor (0x1002 AMD, 0x8086 Intel, 0x10de NVIDIA)
// an Intel GPU of generation 9 (Skylake .. Comet Lake, the UHD 620) or older: its doubles are slow (the tfrags made on the CPU
// unless <PREFIX>TFRAG_CPU=0; issue #113)
bool float64_slow();
// Water Reflections' RT values (ray-traced reflections, rac1-native-game's docs/rendering.md#ray-tracing; with RAC_KNOB_VK_RAY_TRACING 1
// alone, never with 0): acceleration structures and ray queries turned on whenever the device has VK_KHR_acceleration_structure, VK_KHR_ray_query, deferred host operations, bufferDeviceAddress and non-uniform
// sampled-image indexing (<PREFIX>RT=0: never, testing), so the row's RT values can be picked during play
bool rt_enabled();
bool has_shading_rate();             // (with ray queries: a pipeline's fragment shading rate, VK_KHR_fragment_shading_rate)
uint32_t as_scratch_alignment();     // (an acceleration structure build's scratch offset alignment)
VkDeviceAddress buffer_address(VkBuffer b);  // (a buffer made with VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT)

// Core handles
VkInstance instance();
VkPhysicalDevice physical_device();
VkDevice device();
uint32_t graphics_queue_family();
VkQueue graphics_queue();
VkCommandBuffer cmd();
VkDescriptorPool imgui_descriptor_pool();
VkFormat color_format();
VkFormat swapchain_format();
VkFormat depth_stencil_format();
uint32_t frame_index();
uint64_t frame_number();
int main_width();
int main_height();
int current_target_width();
int current_target_height();
const RenderTarget& current_target();

// Scene render targets ("FBO 0" and ScaledScene)
GpuImage& main_color_image();
GpuImage& main_depth_image();
GpuImage& active_color_image();
GpuImage& active_depth_image();
void scaled_scene_begin(int win_w, int win_h, int bw, int bh);
void scaled_scene_end(int win_w, int win_h);
bool scaled_scene_active();

// Dynamic rendering & state
void push_target(const RenderTarget& rt, bool clear_color = false, const float rgba[4] = nullptr,
                 bool clear_depth = false, float depth_val = 1.0f, bool clear_stencil = false, uint32_t stencil_val = 0);
void push_target_deferred(const RenderTarget& rt, bool clear_color = false, const float rgba[4] = nullptr,
                          bool clear_depth = false, float depth_val = 1.0f, bool clear_stencil = false, uint32_t stencil_val = 0);
void pop_target();
void ensure_rendering();
void end_rendering();
bool rendering_active();
void local_read_barrier();
bool state_cache_enabled();
uint64_t render_pass_id();
void state_cache_stats(uint64_t* vp_skip, uint64_t* vp_emit, uint64_t* sc_skip, uint64_t* sc_emit);
void set_viewport(int x, int y, int w, int h, float min_depth = 0.0f, float max_depth = 1.0f);
void get_viewport(int out_vp[4]);
void set_scissor(bool enable, int x = 0, int y = 0, int w = 0, int h = 0);
// (M23) the scissor as set_scissor left it (whether on, its box in GL's coordinates): a drawer that turns it off puts it back
bool get_scissor(int out_rect[4]);
void clear_attachments(bool color, const float rgba[4], bool depth, float depth_val = 1.0f,
                       bool stencil = false, uint32_t stencil_val = 0);

// Memory & buffers
uint32_t find_memory_type(uint32_t type_bits, VkMemoryPropertyFlags props);
// the flags of a buffer the CPU reads back: host-visible, coherent and cached when the device has such memory (reads from
// uncached, write-combined memory are slow: about 3.5 ms for a 640x448 picture on an APU, far more over PCIe)
VkMemoryPropertyFlags readback_memory_flags();
bool create_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, GpuBuffer& out, bool map = false);
void destroy_buffer(GpuBuffer& buf);
void destroy_buffer_now(GpuBuffer& buf);
bool upload_buffer(GpuBuffer& dst, const void* data, VkDeviceSize size, VkBufferUsageFlags usage);
RingAlloc alloc_ring(VkDeviceSize size, VkDeviceSize alignment = 256);

// Images & transfers
bool create_image(uint32_t w, uint32_t h, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect,
                  GpuImage& out, uint32_t layers = 1, VkImageCreateFlags flags = 0,
                  VkImageViewType view_type = VK_IMAGE_VIEW_TYPE_2D, uint32_t mip_levels = 1);
// (M57) create_image's of one layer and one level, without the driver's own compression of it (VK_EXT_image_compression_control: a
// depth image's tiles, a colour one's blocks); an ordinary image where the device has no such control
bool create_image_uncompressed(uint32_t w, uint32_t h, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect, GpuImage& out);
void destroy_image(GpuImage& img);
void destroy_image_now(GpuImage& img);
void transition_image(VkCommandBuffer cb, GpuImage& img, VkImageLayout new_layout);
void transition_pair(VkCommandBuffer cb, GpuImage& a, VkImageLayout la, GpuImage& b, VkImageLayout lb);
// upload_image_2d, blit_image, copy_image: inside a frame, in the frame's command buffer; between frames (a level's load), in the
// upload batch - one command buffer, its texels in staging chunks, submitted at the next begin_frame without a wait (or waited for
// by submit_immediate, wait_idle, a destroy_*_now) - never a submit and a wait of their own
void upload_image_2d(GpuImage& img, const void* data, size_t byte_size, int x = 0, int y = 0, int w = -1, int h = -1,
                     int row_length = 0, uint32_t layer = 0, uint32_t mip_level = 0);
void blit_image(GpuImage& src, int sx0, int sy0, int sx1, int sy1, GpuImage& dst, int dx0, int dy0, int dx1, int dy1,
                VkFilter filter = VK_FILTER_NEAREST, VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT,
                VkImageLayout dst_final_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
void read_image_rgba(GpuImage& src, int w, int h, void* out_rgba);
// (M23) the w x h texels at (x, y) of one aspect of `src` (colour: RGBA bytes; depth: 32-bit floats), `texel` bytes each, waited for
// (M34: `layer`, the array layer read)
void read_image_region(GpuImage& src, VkImageAspectFlags aspect, int x, int y, int w, int h, size_t texel, void* out, uint32_t layer = 0);
// (M52, <PREFIX>PERF_ZREAD_COPY) read_image_region's copy recorded in the frame's commands now, and the frame's commands so far handed to
// the GPU with a fence of their own (submit_split's way: called where the drawers bind again): the texels are there once that part has
// run, long before the frame's end. read_fenced_take waits for that fence and copies them out; read_fenced_wait only waits (a copy not
// taken); read_fenced_free at the end. One read at a time per FencedRead (a second waits for the first's fence first)
struct FencedRead {
    GpuBuffer buf{};
    VkFence fence = VK_NULL_HANDLE;
    size_t bytes = 0;
    bool pending = false;
};
bool read_image_region_fenced(GpuImage& src, VkImageAspectFlags aspect, int x, int y, int w, int h, size_t texel, FencedRead& fr);
void read_fenced_take(FencedRead& fr, void* out);
void read_fenced_wait(FencedRead& fr);
void read_fenced_free(FencedRead& fr);
// A same-size copy (vkCmdCopyImage: any format, the depth and the stencil too, unlike a blit), each image left in `final`
void copy_image(GpuImage& src, int sx, int sy, GpuImage& dst, int dx, int dy, int w, int h, VkImageAspectFlags aspect,
                VkImageLayout src_final, VkImageLayout dst_final);
void save_ppm(const char* path, int w, int h);

// Descriptors, samplers, pipelines & fallback textures
VkSampler get_sampler(VkFilter min_filter, VkFilter mag_filter, VkSamplerAddressMode wrap_s, VkSamplerAddressMode wrap_t,
                      bool compare = false, VkCompareOp compare_op = VK_COMPARE_OP_LESS_OR_EQUAL, float max_anisotropy = 1.0f,
                      VkSamplerMipmapMode mipmap_mode = VK_SAMPLER_MIPMAP_MODE_NEAREST, float max_lod = 0.25f);
VkDescriptorSet alloc_descriptor_set(VkDescriptorSetLayout layout);
VkShaderModule create_shader_module(const uint32_t* code, size_t size_in_bytes);
VkPipeline create_graphics_pipeline(const GraphicsPipelineDesc& desc);
VkPipeline create_compute_pipeline(VkPipelineLayout layout, VkShaderModule cs);

const GpuImage& white_texture();
const GpuImage& white_texture_array();
const GpuImage& black_uint_texture();
const GpuImage& dummy_depth_2d();
const GpuImage& dummy_depth_array();
const GpuImage& dummy_depth_cube_array();

// Shutdown callbacks registered by rendering modules
void register_shutdown_callback(void (*fn)());

}  // namespace rac::vk
