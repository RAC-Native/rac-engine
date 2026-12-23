// rac/vk/gpu_vk_device.h: rac::gpu::Device (rac/facade/gpu_device.h) on Vulkan (docs/gpu-device.md, step 2). Built with
// RAC_KNOB_VK_GPU_DEVICE 1 (src/rac/vk/CMakeLists.txt) or as the module vk_gpu_device, on the game's own device with volk or the
// loader's prototypes (src/rac/vk/gpu_device/CMakeLists.txt); no game uses it yet.
//
// The device runs on a Vulkan 1.3 device someone else made: rac::vk's (gpu_context_from_rac_vk, once rac::vk is initialised),
// a game's own (rac2's, Deadlocked's VkContext: the same fields), or a test's headless one. It needs dynamic rendering and
// synchronization2 turned on; VK_KHR_dynamic_rendering_local_read for Caps::dst_read, VK_EXT_provoking_vertex for
// Caps::provoking_last (each only where the context says it was turned on).
#pragma once

#include <rac/facade/gpu_device.h>

#if defined(RAC_VK_LOADER_PROTOTYPES) && RAC_VK_LOADER_PROTOTYPES  // (the module vk_gpu_device with RAC_KNOB_VK_GPU_DEVICE_LOADER 1)
#include <vulkan/vulkan.h>
#else
#include <volk.h>
#endif

#include <memory>
#include <mutex>
#include <string>

namespace rac::vk {

struct GpuContext {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    std::uint32_t queue_family = 0;
    VkQueue queue = VK_NULL_HANDLE;
    std::mutex* queue_mutex = nullptr;  // held for every use of `queue` (shared with whoever else submits to it)
    bool local_read = false;            // VK_KHR_dynamic_rendering_local_read turned on
    bool provoking_vertex = false;      // VK_EXT_provoking_vertex's provokingVertexLast turned on
    bool anisotropy = false;            // samplerAnisotropy turned on
};

// What wrap_image takes on Vulkan: an image someone else owns, its view (a Texture's: an array's, be it of one layer), and where its
// owner keeps its layout
struct GpuSharedImage {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkImageLayout* layout = nullptr;
};
// What picture() gives for an image (rac2's VkPicture)
struct GpuPicture {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
};

// rac::vk's own device as a GpuContext (after rac::vk::init*): `queue_mutex` is the lock everyone submitting to rac::vk's queue
// holds (rac::vk takes none of its own)
GpuContext gpu_context_from_rac_vk(std::mutex* queue_mutex);

// The device on `c` (init not called: the caller passes the game's shader table). Null when `c` has no device.
std::unique_ptr<rac::gpu::Device> create_gpu_device(const GpuContext& c);

}  // namespace rac::vk
