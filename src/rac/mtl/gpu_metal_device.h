// rac/mtl/gpu_metal_device.h: rac::gpu::Device (rac/facade/gpu_device.h) on Metal (docs/gpu-device.md, step 3). A FIRST FORM:
// compiled and its self-test run on macOS by CI only (tests/gpu_metal); no game uses it, no CMake module builds it yet.
//
// From rac2-native-game 9883cd7 src/render/metal/metal_gs_device.mm's way of working (read only): one command buffer per
// slot on the caller's queue, encoders opened as the calls need them (a render pass from begin_rendering, a blit encoder for
// the transfers, a compute encoder for the dispatches), Metal tracking the resources (no barriers). Objective-C++ with ARC.
//
// The bindings (gpu_device.h's, in Metal's terms): the storage buffers at [[buffer(0..7)]] of every stage, the push data at
// [[buffer(8)]], the inline data at [[buffer(10)]]; the texture array at [[texture(0)]] with [[sampler(0)]], the frame at
// [[texture(1)]] with [[sampler(1)]]; PipeKey::reads_target by framebuffer fetch ([[color(0)]]). The game's shaders are MSL
// sources (ShaderBlob::code, ::size; ::entry the function; ::group a compute function's threadgroup).
#pragma once

#include <rac/facade/gpu_device.h>

#include <memory>

namespace rac::mtl {

// `device` an id<MTLDevice>, `queue` an id<MTLCommandQueue> (bridged, not retained by the caller's pointer: the device keeps
// its own references). Null when either is null.
std::unique_ptr<rac::gpu::Device> create_gpu_device(void* device, void* queue);

// What picture() gives for an image: its id<MTLTexture> (bridged)
struct GpuPicture {
    void* texture = nullptr;
};

}  // namespace rac::mtl
