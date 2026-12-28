// rac/gx2/gpu_gx2_device.h: rac::gpu::Device on the Wii U's GX2 (docs/gpu-device.md; built for CafeOS only, RAC_KNOB_GX2_GPU_DEVICE).
//
// What the native world renderer (rac/scene/world_renderer.h) needs, first: buffers, textures, pipelines, indexed instanced draws,
// the game's own target and depth (begin_external / join_rendering). The rest says why it refuses, once, on stderr.
//
// Shaders: ShaderBlob::code is a .gsh (CafeGLSL's, one stage a blob), size its bytes; made by tools/gx2/gx2_shaders.py, either from the ones
// written for this GPU (src/rac/gx2/shaders) or from the scene's Vulkan GLSL. What a shader reads is said by its names, B a binding of the
// draw's buffers (Bindings::buffers):
//   rac_v<B>_<stride>_<offset>, rac_i<B>_...  an attribute of buffer B's elements, by vertex / by instance (its type the shader's; _n16: two
//                    unorm of 16 bits; _s16: two or four of 16 bits with a sign, as the number they are): the fetch shader reads it,
//                    draw_instanced's vbase and first_inst are the GPU's own
//   rac_buf_<B>      buffer B's words, an R32UI texture of kBufferRow a row (texelFetch); rac_buf4f_<B> the same memory by four floats
//                    (RGBA32F, a quarter as many a row), rac_buf4u_<B> by four words (RGBA32UI, the same rows); rac_buf8_<B> by four
//                    bytes, 0 .. 1 (RGBA8, kBufferRow a row)
//   rac_tex_8 / 9 / 11  the texture array, the frame, the second frame
//   Push             the push constants' block (vertex and pixel shader)
//   RacDraw          (the ones made from the Vulkan GLSL, which pull everything: no attributes) the base vertex, the first instance, the
//                    buffers' offsets in words. A shader without it gets no offsets but its attributes'
//
// The GPU reads little-endian words, the PowerPC writes big-endian ones. Therefore:
// - a Storage buffer's words are the GPU's order only after wrote(): the CPU writes them as it holds them, then says which bytes it wrote;
//   wrote() turns them over where they are. So the CPU does not read a Storage buffer's bytes after wrote(), nor calls it twice on bytes
//   it did not write again (the world renderer and FrameData follow each write with one wrote() of its bytes; the scene's other renderers do
//   not call it yet). Every field of a Storage buffer is a 32-bit word, or packed in one by shifts;
// - an Index buffer holds 32-bit indices as the CPU writes them (GX2_INDEX_TYPE_U32);
// - a Staging buffer's words are an image's RGBA8 texels as uint32_t (R in the low byte, as on the PC): upload_image turns them over;
// - the push constants and the draw's own block are written turned over into the slot's ring.
// What the CPU wrote is invalidated in the GPU's caches once, before the next draw (wrote() only puts it in memory: it may be called many
// times a frame).
//
// Clip space: GL's, which is what the games' other GX2 renderers draw with: z -w .. w and the viewport's depth 0 .. 1 (a view's DepthMap is
// made for it: Vulkan's 0 .. w is not what is asked of this device), y up: the picture is the Vulkan device's turned over, its first row
// at the bottom, as the PC game's frame is kept (the scene's rows_up views come out upright). The device goes with it: a viewport's and
// a scissor's y count from the target's bottom, the front faces are the clockwise ones.
//
// The device has no GX2 context state of its own: it draws in the one that is set, puts in it every state its draws depend on
// (begin_external) and leaves it to Gx2Target::after to put back what the game expects. An upload's surface copies change the GPU's state
// behind the context's back: Gx2Host::restore sets the game's context again after them (submit_slot).
// Slots: each one's GPU work is waited for by the timestamp of the first submission after it (GX2WaitTimeStamp; what is not submitted yet
// is, first); a slot's ring and its temporary images are reused or freed then.
#pragma once

#include <rac/facade/gpu_device.h>

#include <cstdint>
#include <memory>

struct GX2ColorBuffer;
struct GX2DepthBuffer;

namespace rac::gx2 {

constexpr std::uint32_t kBufferRowLog2 = 11;  // a Storage buffer's texture: 2048 words a row (gx2_shaders.py ROW_LOG2)
constexpr std::uint32_t kBufferRow = 1u << kBufferRowLog2;

// How it draws: the same picture but where said. For measuring, and for finding out what a console does not like
struct Gx2Tuning {
    bool early_z = true;           // the pixel shaders' depth test before them (DB_SHADER_CONTROL's Z_ORDER EARLY_Z_THEN_LATE_Z)
    std::uint32_t vs_gprs = 128;   // the vertex shaders' share of the 248 GPRs (0: GX2's own, 48): how many of them run at once. The world's take
                                   // 12 and 22, its pixels' 3 (measured on a console with others of 22: 11.9 clocks a vertex at 48, 5.6 at 128)
    bool base_instance = true;     // the first instance as the GPU's start instance; false: as the instances' buffer's address
    bool trilinear = true;         // false: Sampler::mip_linear taken as the nearest mip (one bilinear sample a pixel instead of two)
    std::uint32_t mip_perf = 0;    // 0 .. 7: how much of the way between two mips is sampled from the nearer one alone (one bilinear sample
                                   // instead of two): 0 none, the exact picture
    bool cemu = false;             // for the pictures of Cemu 2.6 alone, which reads some things the way no game of the console's asks for: a
                                   // Storage buffer has a copy as the CPU wrote it, the attributes and the words by four read from it (Cemu has
                                   // few formats of attributes in the GPU's order, and turns RGBA32UI texels over), and a row more that each
                                   // write changes (it looks for changes at one word of a few). Twice the memory
    // (testing)
    std::uint32_t max_draws = 0;   // the draws past these of a begin_external .. end_external not made (0: all of them)
    std::uint32_t flush_every = 0; // the commands sent to the GPU after each so many draws (0: never)
    bool pixels_off = false;       // 8 x 8 pixels at the target's middle: the vertices' time alone
};

// What the game gives the device (all optional)
struct Gx2Host {
    // MEM2 memory for the GPU; null: MEMAllocFromDefaultHeapEx / MEMFreeToDefaultHeap
    void* (*alloc)(std::uint32_t size, std::uint32_t align, void* user) = nullptr;
    void (*free)(void* p, void* user) = nullptr;
    // the game's context state set again (after a slot's uploads); null: none set
    void (*restore)(void* user) = nullptr;
    void* user = nullptr;
    std::uint32_t ring_bytes = 512u << 10;  // a slot's memory for the blocks (the push constants, RacDraw): 256 bytes each one that changes
    Gx2Tuning tuning;
};
// Device::begin_external's native_cmd: the game's drawing, joined
struct Gx2Target {
    const GX2ColorBuffer* colour = nullptr;  // drawn into (render target 0)
    GX2DepthBuffer* depth = nullptr;         // (null: none)
    // called by end_external: the state the game's own drawing expects, put back (its shader mode, viewport, scissor, depth and colour
    // control, clip control: the device leaves its own)
    void (*after)(void* user) = nullptr;
    void* user = nullptr;
};

// The device (init not called: the caller passes the shaders' table). There where it is compiled alone: RAC_KNOB_GX2_GPU_DEVICE 1, on CafeOS
std::unique_ptr<gpu::Device> create_gpu_device(const Gx2Host& host);

}  // namespace rac::gx2
