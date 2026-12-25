// rac::gpu::Device (rac/facade/gpu_device.h) on Direct3D 12, for a game that draws through the facade on a device of its own
// (docs/d3d12.md, section 6). Windows only. It shares nothing with the layer under rac::vk (rac/vk/d3d12): that one has one
// recording thread and one frame, a game of the facade records its slots on a thread and its window's frames on another.
//
// The shaders: a ShaderBlob holds DXIL, or the SPIR-V the game gives its Vulkan device: that one's DXIL is then looked up among
// what add_gpu_shaders was given, by the SPIR-V's own bytes. tools/d3d12/spirv_table.py makes that table from the game's SPIR-V
// files when it is built, so a game's shader tables stay as they are.
#pragma once

#include <rac/facade/gpu_device.h>

#include <cstdint>
#include <memory>
#include <mutex>

struct ID3D12Device;
struct ID3D12CommandQueue;
struct ID3D12Resource;

namespace rac::d3d12 {

// The game's device and its direct queue; `queue_mutex` is held for every use of the queue
struct GpuContext {
    ID3D12Device* device = nullptr;  // (feature level 12_0, shader model 6.6: gpu_device_missing)
    ID3D12CommandQueue* queue = nullptr;
    std::mutex* queue_mutex = nullptr;
};

// What wrap_image takes: an image someone else owns and where its owner keeps its state (D3D12_RESOURCE_STATES, the same for all
// its subresources; null: it stays in the state picture() leaves one in)
struct GpuSharedImage {
    ID3D12Resource* image = nullptr;
    std::uint32_t* state = nullptr;
};
// What picture() gives for an image: RGBA8, in the state kPictureState once sample() was called on it and its slot submitted
struct GpuPicture {
    ID3D12Resource* image = nullptr;
};
constexpr std::uint32_t kPictureState = 0x40 | 0x80;  // (NON_PIXEL_SHADER_RESOURCE | PIXEL_SHADER_RESOURCE)

// A shader's DXIL and what the device must know of it
struct GpuShader {
    std::uint64_t spirv = 0;  // (spirv_hash of the SPIR-V it was made from)
    const void* dxil = nullptr;
    std::uint32_t size = 0;
    std::uint32_t uavs = 0;  // (a bit for each storage buffer binding it may write: a UAV, the others SRVs)
};
// The table spirv_table.py made (its arrays must live as long as the program); `n` more shaders each call
void add_gpu_shaders(const GpuShader* shaders, std::uint32_t n);
// The device's own shaders (its blits), in the same table: vertex, colour, depth
void set_gpu_util_shaders(const GpuShader (&blit)[3]);
// The table's shader made from this SPIR-V (null: none)
const GpuShader* find_gpu_shader(const void* spirv, std::uint64_t bytes);
std::uint64_t spirv_hash(const void* spirv, std::uint64_t bytes);  // (FNV-1a over the 32-bit words)

// What this device lacks for create_gpu_device, in words (null: nothing)
const char* gpu_device_missing(ID3D12Device* device);

// The device on `c` (init not called: the caller passes the game's shader table). Null when `c` has no device.
// Direct3D 12 has no reading of the target's own pixel: a PipeKey::reads_target draw reads a copy of it made just before
// (Caps::dst_read_copies: give Bindings::reach, and not in a joined rendering).
std::unique_ptr<rac::gpu::Device> create_gpu_device(const GpuContext& c);

}  // namespace rac::d3d12
