// rac/facade/gpu_device.h: the thin GPU device the shared renderers draw through (docs/DESIGN.md 12.2, docs/gpu-device.md).
// SKETCH (design/gpu-device, 2026-12-10): no game includes it yet, no implementation exists; tests/facade compiles it and a
// null device against it. Drawn from rac2-native-game 9883cd7 src/render/gs/gs_device.h (GsDevice) and Deadlocked's 8fb60ae
// src/render/mrp/mrp_device.h (MrpDevice, itself after GsDevice): the operations both make, without the GS's own (its rows
// scaled through a copy, its ties, its tfrags: they stay the game's, on top of this one: docs/gpu-device.md section 3).
//
// A device, one per graphics API (Vulkan over rac::vk's context; Metal), owns the GPU's objects and turns each call into its
// API's commands in the order the calls come. It decides nothing. The calls come from one thread (the drawing's).
//
// Unlike the facades of stage B (a game's header, resolved at compile time) this is a run-time interface: the API is chosen
// at run time (Vulkan or Metal, the options' renderer row), and a call is a command recorded, not an accessor read in a loop.
//
// Clip space is Vulkan's: y down, depth 0 .. 1. MSL shaders for a Metal device write y up themselves (as SPIRV-Cross does with
// its flip), so one renderer draws the same picture on both.
//
// What every device must run (MoltenVK and Metal included): no 64-bit floats in shaders; the provoking vertex is the first
// (PipeKey::provoking_last 0) unless the device says otherwise (Caps::provoking_last); push data at most kPushBytes (Vulkan's
// guaranteed minimum); at most kBuffers storage buffers a draw. No default arguments on the virtuals (an override would not
// inherit them).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rac::gpu {

constexpr int kMaxSlots = 3;          // command buffers in flight (rac2's kGsSlots, Deadlocked's kMrpSlots)
constexpr int kBuffers = 8;           // storage buffers a draw or a dispatch sees (set 0, bindings 0 .. kBuffers - 1)
constexpr std::uint32_t kPushBytes = 128;
constexpr std::uint32_t kInlineBytes = 1024;  // (Bindings::inline_data) a draw's own constant data beyond the push, e.g. a CLUT

// ---- resources ----
enum class BufferKind : std::uint8_t {
    Vertex,    // a vertex stream
    Index,     // 32-bit indices
    Storage,   // read and written by shaders and the CPU
    Staging,   // the CPU's data for an upload
    Readback,  // a copy's destination (read_image, read_rows)
    Indirect,  // draw / dispatch commands written by the GPU or the CPU
};
// Mapped while it lives: the CPU writes and reads `ptr` directly (unified memory on Apple, host-visible elsewhere)
struct Buffer {
    std::uint8_t* ptr = nullptr;
    std::uint64_t size = 0;
    BufferKind kind = BufferKind::Storage;

protected:
    Buffer() = default;
    ~Buffer() = default;
};

enum class ImageKind : std::uint8_t {
    Target,   // RGBA8 drawn into; copied from and to, sampled, read back; read by its own pixels where Caps::dst_read
    Depth,    // 32-bit float depth
    Texture,  // RGBA8 layers with their mips, sampled
    Picture,  // an RGBA8 picture handed to the window's renderer (picture()), or one wrapped (wrap_image)
    // (Caps::color_formats) a pass's own colour images in other formats, with their mips: drawn into at mip 0 (a rendering
    // without depth: a pipeline's formats are its rendering's), sampled with all their mips as a frame (binding 9 or 11), their mips made from mip 0 by
    // make_mips; copied, blitted and cleared as a Target (rac2's ambient occlusion's pyramid, occlusion and blur)
    ColorF16,   // RGBA16F
    ColorR8,    // R8 unorm
    ColorRG16F, // RG16F
    DepthStencil, // (Caps::stencil) a Depth with an 8-bit stencil, for PipeKey::stencil
    DepthLayers,  // (Caps::shadow_maps) 32-bit float depths in layers, uploaded or wrapped: frame1 alone, with Sampler::compare
};
struct Image {
    ImageKind kind = ImageKind::Texture;
    std::uint32_t w = 0, h = 0, layers = 1, mips = 1;

protected:
    Image() = default;
    ~Image() = default;
};

struct Rect {
    std::int32_t x = 0, y = 0;
    std::uint32_t w = 0, h = 0;
};
struct CopyRegion {
    std::int32_t sx = 0, sy = 0, dx = 0, dy = 0;
    std::uint32_t w = 0, h = 0;
};

// ---- shaders and pipelines ----
// Shaders by number: the game's table (its SPIR-V for Vulkan, its MSL for Metal), handed to init. The engine's shared
// renderers will add theirs to the game's table (docs/gpu-device.md section 4).
using ShaderId = std::uint32_t;
enum class ShaderStage : std::uint8_t { Vertex, Fragment, Compute };
struct ShaderBlob {
    ShaderId id = 0;
    ShaderStage stage = ShaderStage::Vertex;
    const void* code = nullptr;  // SPIR-V words or MSL source, by the device's API
    std::uint64_t size = 0;
    const char* entry = "main";
    std::uint16_t group[3] = {1, 1, 1};  // (Metal, a compute shader) its threadgroup's size: SPIR-V carries its own, MSL does not
};
// A draw's vertex input (PipeKey::vertex_layout): one or two streams and their attributes. Stream 0 (Bindings::vertices) is read
// per vertex; stream 1 (Bindings::vertices1, with stride1 != 0) per vertex or, with instance1, per instance (rac2's instanced
// ties: the template's vertices and each instance's record). Vulkan: bindings 0 and 1, the attributes at their locations;
// Metal: the streams at [[buffer(kMetalVertexBuffer)]] and [[buffer(kMetalVertexBuffer + 1)]], the attributes at
// [[attribute(location)]] ([[stage_in]]).
enum class VertexFormat : std::uint8_t {
    F32x1, F32x2, F32x3, F32x4,  // floats
    U8x4Norm,                    // four bytes as 0 .. 1 (a colour)
    U32x1, U32x2, U32x4,         // unsigned integers
};
struct VertexAttr {
    std::uint8_t location = 0;
    VertexFormat format = VertexFormat::F32x4;
    std::uint16_t offset = 0;  // in its stream's element
    std::uint8_t stream = 0;   // 0 or 1
};
constexpr int kVertexAttrs = 8;
constexpr unsigned kMetalVertexBuffer = 16;
struct VertexLayout {
    std::uint16_t stride = 0;     // stream 0's
    std::uint8_t count = 0;
    VertexAttr attrs[kVertexAttrs] = {};
    std::uint16_t stride1 = 0;    // stream 1's (0: no stream 1)
    std::uint8_t instance1 = 0;   // stream 1 read per instance (draw_instanced's instances), not per vertex
};

struct ShaderTable {
    const ShaderBlob* blobs = nullptr;
    std::uint32_t count = 0;
    const VertexLayout* layouts = nullptr;  // PipeKey::vertex_layout n is layouts[n - 1]
    std::uint32_t layout_count = 0;
    // (optional) what pipeline_cache_data() gave an earlier run (Vulkan: a VkPipelineCache's data, checked by the driver;
    // Metal: unused, its driver keeps its own)
    const void* pipeline_cache = nullptr;
    std::uint64_t pipeline_cache_size = 0;
};

// Everything a pipeline is made from; two draws with equal keys use the same pipeline. Numbers are Vulkan's (a device maps
// them to its own API's)
// PipeKey::stencil: a counter a pixel, from where clear_stencil put it (both faces, whatever their winding)
enum Stencil : std::uint8_t {
    kStencilOff,
    kStencilUp,      // one more where the depth test passes
    kStencilDown,    // one less there
    kStencilInside,  // drawn only where it is more than it was at the start
    kStencilMark,    // where it is drawn: one more than the start whatever it was, so bit 0 is set (and only there, after clear_stencil)
};
struct PipeKey {
    ShaderId vs = 0, fs = 0;
    std::uint8_t blend = 0;          // 0 off; else on with the factors and the operation below
    std::uint8_t blend_op = 0;       // VkBlendOp
    std::uint8_t src = 1, dst = 0;   // VkBlendFactor (colour)
    std::uint8_t src_a = 1, dst_a = 0;  // VkBlendFactor (alpha)
    std::uint8_t depth_test = 0;     // VkCompareOp + 1 (0: no test)
    std::uint8_t depth_write = 0;    // (the depth's three: dynamic state, never a pipeline of their own: Caps::dynamic_depth)
    std::uint8_t write_mask = 0xf;   // R G B A
    std::uint8_t topology = 0;       // 0 triangle list, 1 triangle strip, 2 line list, 3 point list
    std::uint8_t cull = 0;           // 0 none, 1 back (counter-clockwise front), 2 front
    std::uint8_t provoking_last = 0; // (Caps::provoking_last) flat shading from the last vertex
    std::uint8_t vertex_layout = 0;  // 0: no vertex input (the shaders pull); n: ShaderTable::layouts[n - 1], Bindings::vertices
    std::uint8_t reads_target = 0;   // (Caps::dst_read) the fragment shader reads the target's pixel
    std::uint8_t alpha_op = 0;       // the alpha's operation: 0 blend_op's; else VkBlendOp + 1 (rac2's GS: add, whatever the colour's)
    std::uint8_t pad[1] = {};  // (the device's own: the rendering's formats, which it takes from begin_rendering's images)
    std::uint32_t variant = 0;       // the game's own bits (rac2's kGsPipe* shader choices): part of the key, not read by the device
    std::uint8_t stencil = 0;        // (Caps::stencil) Stencil; the rendering has a DepthStencil or is a joined one with a stencil
    std::uint8_t bias = 0;           // 1: what a map of the sun's holds, a little farther than it is (nearer is less), more at a slant
    std::uint8_t rest[2] = {};       // (0)
};

// Sampling a texture
struct Sampler {
    std::uint8_t linear = 0, mip_linear = 0, clamp_u = 1, clamp_v = 1;
    std::uint8_t anisotropic = 0;  // (linear) sharp on a surface seen at a slant, where the GPU can: up to 16 samples a pixel
    std::uint8_t compare = 0;      // (frame1, a DepthLayers) how much of what is sampled is no nearer than the value asked: 0 .. 1
};

// What a draw or a dispatch binds besides its pipeline. The shaders see set 0: storage buffers at bindings 0 .. kBuffers - 1,
// the texture array at 8, the frame at 9, the inline data at 10 (a storage buffer), a second frame at 11; the push constants
// (kPushBytes); set 1
// binding 0, with PipeKey::reads_target, the target's pixel (an input attachment)
struct Bindings {
    const Buffer* buffers[kBuffers] = {};
    std::uint64_t offsets[kBuffers] = {};
    const Buffer* vertices = nullptr;  // (PipeKey::vertex_layout) the vertex stream (stream 0)
    std::uint64_t vertex_offset = 0;
    const Buffer* vertices1 = nullptr;  // (VertexLayout::stride1) stream 1
    std::uint64_t vertex_offset1 = 0;
    const Image* texture = nullptr;    // a Texture, sampled as an array (binding 8; none: a white 1x1)
    Sampler sampler;
    const Image* frame = nullptr;      // a Target, a Picture or a one-layer Texture (its mip 0 .. ), sampled as one image (binding 9;
                                       // none: a black 1x1)
    Sampler frame_sampler;             // (the frame's; nearest and clamped unless set)
    const Image* frame1 = nullptr;     // a second image sampled as one (binding 11; none: a black 1x1), as `frame`; with
                                       // frame1_sampler.compare a DepthLayers, sampled as an array (none: as far as can be)
    Sampler frame1_sampler;
    std::uint8_t push[kPushBytes] = {};
    std::uint32_t push_size = 0;
    const void* inline_data = nullptr;  // up to kInlineBytes the device copies into the slot's own memory (a CLUT)
    std::uint32_t inline_size = 0;
    // (optional) the inline data's identity in the game: an id given before in the same slot means the same bytes, not copied
    // again (rac2's CLUT, uploaded once a slot); 0 none: copied each draw
    std::uint64_t inline_id = 0;
    float blend_const = 0.0f;           // the blend's constant factor
    // (PipeKey::reads_target, a device with Caps::dst_read_copies) the target's pixels the draw can touch, at least: what is copied
    // before it. w 0: the whole scissor
    Rect reach;
};

// ---- what a device can do ----
struct Caps {
    bool dst_read = false;        // a draw reads its target's pixel (PipeKey::reads_target)
    bool dst_read_copies = false; // (dst_read) from a copy of the target the device makes before each such draw (Direct3D 12): worth a
                                  // Bindings::reach
    bool indexed = true;          // draw_indexed
    bool instanced = false;       // draw_instanced
    bool indirect = false;        // draw_indirect
    bool compute = false;         // dispatch
    bool provoking_last = false;  // PipeKey::provoking_last honoured
    bool timestamps = false;      // pass_begin / pass_end measure (set_gpu_time); Metal: a slot's whole command buffer
    bool prologue = false;        // begin_prologue: commands a slot's queue runs before all of its others (rac2's tfrags' dispatch)
    bool color_formats = false;   // the ImageKind Color* images, make_mips
    bool dynamic_depth = false;   // PipeKey's depth_test / depth_write set per draw, the same pipeline for any of them (Vulkan 1.3's
                                  // extended dynamic state; Metal's depth-stencil state)
    bool stencil = false;         // ImageKind::DepthStencil, PipeKey::stencil, clear_stencil (Vulkan; Metal: not yet)
    bool shadow_maps = false;     // ImageKind::DepthLayers, Sampler::compare (Vulkan; Metal: not yet)
    std::uint32_t max_image = 8192;  // the largest image's side
};

class Device {
public:
    virtual ~Device() = default;
    virtual bool init(const ShaderTable& shaders, int slots, std::string& error) = 0;
    virtual const Caps& caps() const = 0;
    virtual const char* tag() const = 0;  // the logs' prefix ("gpu-vk")

    // ---- resources (null: failed) ----
    virtual Buffer* make_buffer(BufferKind kind, std::uint64_t size) = 0;
    virtual void destroy(Buffer* b) = 0;  // (the GPU done with it: after its slot's wait or wait_idle)
    virtual Image* make_image(ImageKind kind, std::uint32_t w, std::uint32_t h, std::uint32_t layers, std::uint32_t mips) = 0;
    virtual void destroy(Image* im) = 0;
    // An image the window's renderer (or another API object) owns, seen as one of ours: a VkImage / MTLTexture
    virtual Image* wrap_image(ImageKind kind, std::uint32_t w, std::uint32_t h, const void* native) = 0;
    // What the window's renderer shows for a Picture (its own type: rac2's VkPicture / MtlPicture)
    virtual const void* picture(Image* im) = 0;
    // (optional) these pipelines made now, not at their first draw (with ShaderTable::pipeline_cache: fast)
    virtual void warm_pipelines(const PipeKey* /*keys*/, std::uint32_t /*n*/) {}
    // (optional) the pipeline cache's data to keep for the next run (ShaderTable::pipeline_cache); empty: none
    virtual std::vector<std::uint8_t> pipeline_cache_data() { return {}; }

    // ---- slots: a slot's commands are recorded between begin_slot and submit_slot ----
    virtual void wait_slot(int slot) = 0;            // its last submission done on the GPU
    virtual void begin_slot(int slot) = 0;
    virtual std::uint64_t submit_slot(int slot) = 0;  // (the microseconds spent waiting for the queue)
    virtual void wait_idle() = 0;
    // Recording into a command buffer the caller owns (the window's frame: rac1 / rac3's rac::vk renderers) instead of a slot's,
    // until end_external; nothing is submitted. `slot` names the per-slot memory (inline data, descriptors) to use, from its
    // start with `fresh`: the first time in a recording of native_cmd. Without it the same recording goes on
    virtual void begin_external(const void* native_cmd, int slot, bool fresh) = 0;
    virtual void end_external() = 0;

    // ---- transfers, outside a rendering ----
    virtual void upload_image(Image* im, std::uint32_t layer, std::uint32_t mip, const Buffer* src, std::uint64_t off) = 0;
    virtual void upload_rect(Image* im, Rect r, const Buffer* src, std::uint64_t off) = 0;  // rows of r.w RGBA8 pixels
    virtual void clear_image(Image* im, const float rgba[4]) = 0;
    virtual void clear_depth(Image* depth, float value) = 0;
    virtual void copy_regions(Image* src, Image* dst, const CopyRegion* r, std::uint32_t n) = 0;
    virtual void blit_image(Image* src, Rect s, Image* dst, Rect d, bool linear) = 0;
    virtual void read_image(Image* im, Buffer* dst, std::uint64_t off) = 0;  // mip 0, layer 0; read when the slot is done
    virtual void read_rect(Image* im, Rect r, Buffer* dst, std::uint64_t off) = 0;
    virtual void sample(Image* im) = 0;  // the image sampled by what follows (a Target after it was drawn into or copied)
    // (Caps::color_formats) an image's mips 1 .. made from mip 0, each by a linear blit of the one before (Vulkan's
    // vkCmdBlitImage; Metal's generateMipmaps), then sampled by what follows
    virtual void make_mips(Image* /*im*/) {}

    // ---- compute ----
    virtual void dispatch(ShaderId cs, const Bindings& b, std::uint32_t gx, std::uint32_t gy, std::uint32_t gz) = 0;
    virtual void barrier_compute_to_draw() = 0;
    // (Caps::prologue) what is recorded from begin_prologue to end_prologue goes into the slot's prologue, which its queue runs
    // before everything else of the slot, whenever it was recorded (rac2's tfrags: their records gathered while the slot draws
    // from their output, worked out by one dispatch first). No rendering, no image's layout changed there: dispatches, barriers,
    // buffers. false: none (begin_external's slots, a device without one)
    virtual bool begin_prologue() { return false; }
    virtual void end_prologue() {}

    // ---- rendering ----
    // Into `target` (and `depth`, or none); a clear each when its pointer is not null, else kept
    virtual void begin_rendering(Image* target, Image* depth, const float* clear_rgba, const float* clear_depth) = 0;
    virtual void end_rendering() = 0;
    // (Caps::shadow_maps) Into a layer of a DepthLayers, or a Depth, of this device's own, depths alone, until end_rendering; the pipelines have
    // PipeKey::write_mask 0. False: this device cannot, and nothing was begun
    virtual bool begin_depth(Image* /*map*/, std::uint32_t /*layer*/, const float* /*clear*/) { return false; }
    // (between begin_external and end_external) The rendering the caller began itself in its command buffer, into its own images
    // of these formats (the API's numbers: VkFormat; 0 none): what is drawn until leave_rendering goes into it, and the caller ends
    // it. The viewport is the caller's or set_viewport's. No PipeKey::reads_target there. False: this device cannot
    virtual bool join_rendering(std::uint32_t /*colour*/, std::uint32_t /*depth*/, std::uint32_t /*stencil*/) { return false; }
    virtual void leave_rendering() {}
    // (Caps::stencil; inside a rendering) the stencil's counters of `area` put back at their start
    virtual void clear_stencil(const Rect& /*area*/) {}
    // A view's rectangle (split screen: each view its own viewport and scissor inside one rendering, docs/gpu-device.md 5)
    virtual void set_viewport(float x, float y, float w, float h, float zmin, float zmax) = 0;
    // (cheap: one command, a game may set it every draw -- rac2's GS does)
    virtual void set_scissor(Rect r) = 0;
    // False: not drawn (no pipeline for the key, or the bindings refused; the device says why on stderr once). Each draw binds
    // only what changed since the one before in the slot: the pipeline, the set, the push constants (compared byte for byte),
    // the depth state. With PipeKey::reads_target the device puts a by-region barrier before the draw (the colour attachment's
    // writes before the input attachment's reads): what earlier draws wrote to a pixel is what the shader reads there, for a
    // draw with no texture (rac2's kGsPipeFetch) and one with a texture (kGsPipeDst) alike; two primitives of one draw that
    // cover the same pixel still race (the game splits them, as rac2's core does)
    virtual bool draw(const PipeKey& k, const Bindings& b, std::uint32_t first, std::uint32_t count) = 0;
    // (an indexed draw past the end of `ib` is refused too, with or without instances: index_range.h says why)
    virtual bool draw_indexed(const PipeKey& k, const Bindings& b, const Buffer* ib, std::uint32_t first, std::uint32_t count,
                              std::int32_t vbase) = 0;
    virtual bool draw_instanced(const PipeKey&, const Bindings&, const Buffer* /*ib*/, std::uint32_t /*first*/, std::uint32_t /*count*/,
                                std::int32_t /*vbase*/, std::uint32_t /*first_inst*/, std::uint32_t /*ninst*/) {
        return false;
    }
    virtual bool draw_indirect(const PipeKey&, const Bindings&, const Buffer* /*cmds*/, std::uint64_t /*off*/, std::uint32_t /*n*/) {
        return false;
    }

    // ---- the GPU's time (Caps::timestamps): segments of a slot's own work (not between begin_external and end_external),
    // each reported once the slot is done (wait_slot, on its caller's thread) to the function set_gpu_time gave: its lane,
    // its name, its first and last timestamps (ms, the GPU's clock) and when the slot was submitted (ms, the steady clock).
    // A game hands it to rac::prof::gpu_time (docs/profiler-lanes.md, L3). At most kPasses a slot; a pass_begin ends the
    // pass still open ----
    using GpuTimeFn = void (*)(void* user, int lane, const char* name, double begin_ms, double end_ms, double submit_ms);
    static constexpr int kPasses = 32;
    virtual void set_gpu_time(GpuTimeFn /*fn*/, void* /*user*/) {}
    virtual void pass_begin(int /*lane*/, const char* /*name*/) {}
    virtual void pass_end() {}

    // ---- a GPU that reads in another byte order than the CPU writes in (GX2: rac/gx2/gpu_gx2_device.h) ----
    // The CPU wrote these bytes of a mapped buffer, `ptr + off` on: called once after each write, for the bytes written, before a draw
    // reads them. Nothing on the other devices
    virtual void wrote(Buffer* /*b*/, std::uint64_t /*off*/, std::uint64_t /*size*/) {}
};

}  // namespace rac::gpu
