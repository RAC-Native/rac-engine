// rac::vk's API with two backends in the game (Windows, RAC_KNOB_VK_D3D12 1; docs/d3d12.md): Vulkan (vk_context.cpp, its API in
// rac::vk::native) and Direct3D 12 (d3d12/, rac::vk::d3d12, which also points volk's function pointers at its own versions of the
// Vulkan commands the games' renderers record). select_backend (vk_backend.h) picks one before init; every call is forwarded to it.
// Compiled only with the knob: otherwise the one backend's functions are rac::vk's own, and a call costs nothing more.
// One line per function of vk_api.inc, in its order (a missing one is a link error in the game).
#include <rac/vk/vk_backend.h>
#include <rac/vk/vk_context.h>
#include "rac_game_config.h"

// (as vk_context.cpp: unset, these are 1 and the GPU row 0)
#ifndef RAC_KNOB_VK_GLFW
#define RAC_KNOB_VK_GLFW 1
#endif
#ifndef RAC_KNOB_VK_IMGUI
#define RAC_KNOB_VK_IMGUI 1
#endif
#ifndef RAC_KNOB_VK_GPU_CHOICE
#define RAC_KNOB_VK_GPU_CHOICE 0
#endif

namespace rac::vk {

namespace native {
#include <rac/vk/vk_api.inc>
}  // namespace native
namespace d3d12 {
#include <rac/vk/vk_api.inc>
}  // namespace d3d12

namespace {
bool g_d3d12 = false;
}  // namespace

void select_backend(Backend b) {
    if (!is_active()) g_d3d12 = b == Backend::kD3D12;
}
Backend backend() { return g_d3d12 ? Backend::kD3D12 : Backend::kVulkan; }
bool backend_available(Backend) { return true; }

#define RAC_FWD(ret, name, params, args) \
    ret name params { return g_d3d12 ? d3d12::name args : native::name args; }
// (what a game sets before init, when the backend may not be picked yet, or may become the other one after a failed init: both)
#define RAC_BOTH(name, params, args) \
    void name params { native::name args; d3d12::name args; }

RAC_FWD(bool, init, (GLFWwindow* window, bool vsync, bool headless), (window, vsync, headless))
#if !RAC_KNOB_VK_GLFW
RAC_BOTH(set_window_system, (const WindowSystem& ws), (ws))
#endif
RAC_FWD(bool, init_no_shaders, (), ())
RAC_FWD(InitFailure, init_failure, (), ())
RAC_FWD(const std::string&, init_failure_text, (), ())
#if RAC_KNOB_VK_GPU_CHOICE
RAC_FWD(const std::vector<GpuInfo>&, list_gpus, (), ())
RAC_FWD(std::string, device_name, (), ())
RAC_BOTH(set_gpu_choice, (const std::string& name, const std::string& uuid), (name, uuid))
#endif
RAC_BOTH(set_device_lost_hook, (void (*fn)(const char* where)), (fn))
RAC_FWD(void, shutdown, (), ())
RAC_FWD(bool, is_active, (), ())
RAC_FWD(void, wait_idle, (), ())
RAC_FWD(void, set_vsync, (bool vsync), (vsync))
RAC_FWD(void, set_frame_timing, (bool on), (on))
RAC_FWD(double, last_frame_gpu_ms, (uint64_t* frame), (frame))
RAC_FWD(double, last_fence_wait_ms, (), ())
RAC_FWD(void, set_force_fifo, (bool on), (on))
RAC_FWD(bool, present_feedback_supported, (), ())
RAC_FWD(void, set_present_feedback, (bool on), (on))
RAC_FWD(void, poll_presents, (), ())
RAC_FWD(void, take_present_times, (std::vector<std::chrono::steady_clock::time_point>& out), (out))
RAC_FWD(bool, limits_queue, (), ())
RAC_FWD(void, wait_frame, (int max_queued), (max_queued))
RAC_FWD(bool, time_shown, (double input_ms), (input_ms))
RAC_FWD(void, take_shown_times, (std::vector<platform::FrameShown>& out), (out))
RAC_FWD(void, begin_frame, (int win_w, int win_h, float clear_r, float clear_g, float clear_b, float clear_a), (win_w, win_h,
        clear_r, clear_g, clear_b, clear_a))
RAC_FWD(void, begin_view_frame, (int w, int h, float clear_r, float clear_g, float clear_b, float clear_a),
        (w, h, clear_r, clear_g, clear_b, clear_a))
#if RAC_KNOB_VK_IMGUI
RAC_FWD(void, render_imgui, (ImDrawData* draw_data), (draw_data))
#endif
RAC_FWD(void, end_frame, (), ())
RAC_FWD(void, flush_cmd, (), ())
RAC_FWD(void, submit_split, (), ())
RAC_FWD(void, submit_immediate, (const std::function<void(VkCommandBuffer)>& fn), (fn))
RAC_FWD(double, timed_submit, (const std::function<void(VkCommandBuffer)>& record), (record))
RAC_FWD(bool, has_float64, (), ())
RAC_FWD(bool, has_vertex_stores, (), ())
RAC_FWD(bool, has_color_write_enable, (), ())
RAC_FWD(bool, has_post_storage, (), ())
RAC_FWD(bool, has_draw_indirect_count, (), ())
RAC_FWD(bool, has_anisotropy, (), ())
RAC_FWD(bool, has_local_read, (), ())
RAC_FWD(bool, has_compression_control, (), ())
RAC_FWD(uint32_t, vendor_id, (), ())
RAC_FWD(bool, float64_slow, (), ())
RAC_FWD(bool, rt_enabled, (), ())
RAC_FWD(bool, has_shading_rate, (), ())
RAC_FWD(uint32_t, as_scratch_alignment, (), ())
RAC_FWD(VkDeviceAddress, buffer_address, (VkBuffer b), (b))
RAC_FWD(VkInstance, instance, (), ())
RAC_FWD(VkPhysicalDevice, physical_device, (), ())
RAC_FWD(VkDevice, device, (), ())
RAC_FWD(uint32_t, graphics_queue_family, (), ())
RAC_FWD(VkQueue, graphics_queue, (), ())
RAC_FWD(VkCommandBuffer, cmd, (), ())
RAC_FWD(VkDescriptorPool, imgui_descriptor_pool, (), ())
RAC_FWD(VkFormat, color_format, (), ())
RAC_FWD(VkFormat, swapchain_format, (), ())
RAC_FWD(VkFormat, depth_stencil_format, (), ())
RAC_FWD(uint32_t, frame_index, (), ())
RAC_FWD(uint64_t, frame_number, (), ())
RAC_FWD(int, main_width, (), ())
RAC_FWD(int, main_height, (), ())
RAC_FWD(int, current_target_width, (), ())
RAC_FWD(int, current_target_height, (), ())
RAC_FWD(const RenderTarget&, current_target, (), ())
RAC_FWD(GpuImage&, main_color_image, (), ())
RAC_FWD(GpuImage&, main_depth_image, (), ())
RAC_FWD(GpuImage&, active_color_image, (), ())
RAC_FWD(GpuImage&, active_depth_image, (), ())
RAC_FWD(void, scaled_scene_begin, (int win_w, int win_h, int bw, int bh), (win_w, win_h, bw, bh))
RAC_FWD(void, scaled_scene_end, (int win_w, int win_h), (win_w, win_h))
RAC_FWD(bool, scaled_scene_active, (), ())
RAC_FWD(void, push_target, (const RenderTarget& rt, bool clear_color, const float rgba[4], bool clear_depth, float depth_val, bool
        clear_stencil, uint32_t stencil_val), (rt, clear_color, rgba, clear_depth, depth_val, clear_stencil, stencil_val))
RAC_FWD(void, push_target_deferred, (const RenderTarget& rt, bool clear_color, const float rgba[4], bool clear_depth, float
        depth_val, bool clear_stencil, uint32_t stencil_val), (rt, clear_color, rgba, clear_depth, depth_val, clear_stencil,
        stencil_val))
RAC_FWD(void, pop_target, (), ())
RAC_FWD(void, ensure_rendering, (), ())
RAC_FWD(void, end_rendering, (), ())
RAC_FWD(bool, rendering_active, (), ())
RAC_FWD(void, local_read_barrier, (), ())
RAC_FWD(bool, state_cache_enabled, (), ())
RAC_FWD(uint64_t, render_pass_id, (), ())
RAC_FWD(void, state_cache_stats, (uint64_t* vp_skip, uint64_t* vp_emit, uint64_t* sc_skip, uint64_t* sc_emit), (vp_skip, vp_emit,
        sc_skip, sc_emit))
RAC_FWD(void, set_viewport, (int x, int y, int w, int h, float min_depth, float max_depth), (x, y, w, h, min_depth, max_depth))
RAC_FWD(void, get_viewport, (int out_vp[4]), (out_vp))
RAC_FWD(void, set_scissor, (bool enable, int x, int y, int w, int h), (enable, x, y, w, h))
RAC_FWD(bool, get_scissor, (int out_rect[4]), (out_rect))
RAC_FWD(void, clear_attachments, (bool color, const float rgba[4], bool depth, float depth_val, bool stencil, uint32_t stencil_val),
        (color, rgba, depth, depth_val, stencil, stencil_val))
RAC_FWD(uint32_t, find_memory_type, (uint32_t type_bits, VkMemoryPropertyFlags props), (type_bits, props))
RAC_FWD(VkMemoryPropertyFlags, readback_memory_flags, (), ())
RAC_FWD(bool, create_buffer, (VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, GpuBuffer& out, bool map),
        (size, usage, props, out, map))
RAC_FWD(void, destroy_buffer, (GpuBuffer& buf), (buf))
RAC_FWD(void, destroy_buffer_now, (GpuBuffer& buf), (buf))
RAC_FWD(bool, upload_buffer, (GpuBuffer& dst, const void* data, VkDeviceSize size, VkBufferUsageFlags usage), (dst, data, size,
        usage))
RAC_FWD(RingAlloc, alloc_ring, (VkDeviceSize size, VkDeviceSize alignment), (size, alignment))
RAC_FWD(bool, create_image, (uint32_t w, uint32_t h, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect, GpuImage&
        out, uint32_t layers, VkImageCreateFlags flags, VkImageViewType view_type, uint32_t mip_levels), (w, h, format, usage,
        aspect, out, layers, flags, view_type, mip_levels))
RAC_FWD(bool, create_image_uncompressed, (uint32_t w, uint32_t h, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags
        aspect, GpuImage& out), (w, h, format, usage, aspect, out))
RAC_FWD(void, destroy_image, (GpuImage& img), (img))
RAC_FWD(void, destroy_image_now, (GpuImage& img), (img))
RAC_FWD(void, transition_image, (VkCommandBuffer cb, GpuImage& img, VkImageLayout new_layout), (cb, img, new_layout))
RAC_FWD(void, transition_pair, (VkCommandBuffer cb, GpuImage& a, VkImageLayout la, GpuImage& b, VkImageLayout lb), (cb, a, la, b,
        lb))
RAC_FWD(void, upload_image_2d, (GpuImage& img, const void* data, size_t byte_size, int x, int y, int w, int h, int row_length,
        uint32_t layer, uint32_t mip_level), (img, data, byte_size, x, y, w, h, row_length, layer, mip_level))
RAC_FWD(void, blit_image, (GpuImage& src, int sx0, int sy0, int sx1, int sy1, GpuImage& dst, int dx0, int dy0, int dx1, int dy1,
        VkFilter filter, VkImageAspectFlags aspect, VkImageLayout dst_final_layout), (src, sx0, sy0, sx1, sy1, dst, dx0, dy0, dx1,
        dy1, filter, aspect, dst_final_layout))
RAC_FWD(void, read_image_rgba, (GpuImage& src, int w, int h, void* out_rgba), (src, w, h, out_rgba))
RAC_FWD(void, read_image_region, (GpuImage& src, VkImageAspectFlags aspect, int x, int y, int w, int h, size_t texel, void* out,
        uint32_t layer), (src, aspect, x, y, w, h, texel, out, layer))
RAC_FWD(bool, read_image_region_fenced, (GpuImage& src, VkImageAspectFlags aspect, int x, int y, int w, int h, size_t texel,
        FencedRead& fr), (src, aspect, x, y, w, h, texel, fr))
RAC_FWD(void, read_fenced_take, (FencedRead& fr, void* out), (fr, out))
RAC_FWD(void, read_fenced_wait, (FencedRead& fr), (fr))
RAC_FWD(void, read_fenced_free, (FencedRead& fr), (fr))
RAC_FWD(void, copy_image, (GpuImage& src, int sx, int sy, GpuImage& dst, int dx, int dy, int w, int h, VkImageAspectFlags aspect,
        VkImageLayout src_final, VkImageLayout dst_final), (src, sx, sy, dst, dx, dy, w, h, aspect, src_final, dst_final))
RAC_FWD(void, save_ppm, (const char* path, int w, int h), (path, w, h))
RAC_FWD(VkSampler, get_sampler, (VkFilter min_filter, VkFilter mag_filter, VkSamplerAddressMode wrap_s, VkSamplerAddressMode wrap_t,
        bool compare, VkCompareOp compare_op, float max_anisotropy, VkSamplerMipmapMode mipmap_mode, float max_lod), (min_filter,
        mag_filter, wrap_s, wrap_t, compare, compare_op, max_anisotropy, mipmap_mode, max_lod))
RAC_FWD(VkDescriptorSet, alloc_descriptor_set, (VkDescriptorSetLayout layout), (layout))
RAC_FWD(VkShaderModule, create_shader_module, (const uint32_t* code, size_t size_in_bytes), (code, size_in_bytes))
RAC_FWD(VkPipeline, create_graphics_pipeline, (const GraphicsPipelineDesc& desc), (desc))
RAC_FWD(VkPipeline, create_compute_pipeline, (VkPipelineLayout layout, VkShaderModule cs), (layout, cs))
RAC_FWD(const GpuImage&, white_texture, (), ())
RAC_FWD(const GpuImage&, white_texture_array, (), ())
RAC_FWD(const GpuImage&, black_uint_texture, (), ())
RAC_FWD(const GpuImage&, dummy_depth_2d, (), ())
RAC_FWD(const GpuImage&, dummy_depth_array, (), ())
RAC_FWD(const GpuImage&, dummy_depth_cube_array, (), ())
RAC_FWD(void, register_shutdown_callback, (void (*fn)()), (fn))

#undef RAC_FWD
#undef RAC_BOTH

}  // namespace rac::vk
