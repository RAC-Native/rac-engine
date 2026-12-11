// rac::gpu::Device on Metal (rac/mtl/gpu_metal_device.h). A first form: CI compiles it and runs tests/gpu_metal on macOS.
#include <rac/mtl/gpu_metal_device.h>

#import <Metal/Metal.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#if !__has_feature(objc_arc)
#error "rac-engine: gpu_metal_device.mm is built with ARC (-fobjc-arc)"
#endif

namespace rac::mtl {

namespace {

using namespace rac::gpu;

constexpr NSUInteger kPushIndex = 8, kInlineIndex = 10;

// blit_image's scaling (Metal's blits copy, they do not scale): one triangle over the destination's rectangle, the source
// sampled at the pixel's centre
const char kInternalMsl[] = R"(
#include <metal_stdlib>
using namespace metal;
struct BlitPush { float2 dst0; float2 dst_size; float2 src0; float2 src_size; float2 src_dim; };
struct BlitOut { float4 pos [[position]]; };
vertex BlitOut blit_vert(uint vid [[vertex_id]]) {
    float2 p = float2(float((vid << 1) & 2u), float(vid & 2u));
    BlitOut o;
    o.pos = float4(p * 2.0 - 1.0, 0.0, 1.0);
    return o;
}
fragment float4 blit_frag(BlitOut in [[stage_in]], constant BlitPush& pc [[buffer(0)]], texture2d<float> src [[texture(0)]],
                          sampler s [[sampler(0)]]) {
    float2 t = (in.pos.xy - pc.dst0) / pc.dst_size;
    return src.sample(s, (pc.src0 + t * pc.src_size) / pc.src_dim);
}
)";
struct BlitPush {
    float dst0[2], dst_size[2], src0[2], src_size[2], src_dim[2];
};

// a colour image's format by its kind, and its index in a pipeline's key (PipeKey::pad[0]'s low bits; 0x80: no depth), as the
// Vulkan device's
constexpr MTLPixelFormat kColorFormats[] = {MTLPixelFormatRGBA8Unorm, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm, MTLPixelFormatRG16Float};
constexpr std::uint8_t format_index(ImageKind k) {
    return k == ImageKind::ColorF16 ? 1 : k == ImageKind::ColorR8 ? 2 : k == ImageKind::ColorRG16F ? 3 : 0;
}
constexpr bool color_kind(ImageKind k) { return k == ImageKind::ColorF16 || k == ImageKind::ColorR8 || k == ImageKind::ColorRG16F; }
constexpr NSUInteger texel_bytes(ImageKind k) {
    return k == ImageKind::ColorF16 ? 8 : k == ImageKind::ColorR8 ? 1 : 4;  // (RG16F, RGBA8, Depth32F: 4)
}
constexpr std::uint8_t kNoDepth = 0x80;

struct MBuf final : Buffer {
    id<MTLBuffer> buf = nil;
};
struct MImg final : Image {
    id<MTLTexture> tex = nil;
    id<MTLTexture> tex2d = nil;  // (a one-layer Texture: a 2D view, for the frame)
    bool wrapped = false;
    GpuPicture pic;
};
id<MTLBuffer> mbuf(const Buffer* b) { return static_cast<const MBuf*>(b)->buf; }
MImg* mimg(Image* i) { return static_cast<MImg*>(i); }
const MImg* mimg(const Image* i) { return static_cast<const MImg*>(i); }

struct KeyHash {
    std::size_t operator()(const PipeKey& k) const {
        std::uint64_t h = 0xcbf29ce484222325ull;
        const auto* p = reinterpret_cast<const std::uint8_t*>(&k);
        for (std::size_t i = 0; i < sizeof k; ++i) h = (h ^ p[i]) * 0x100000001b3ull;
        return static_cast<std::size_t>(h);
    }
};
struct KeyEq {
    bool operator()(const PipeKey& a, const PipeKey& b) const { return std::memcmp(&a, &b, sizeof a) == 0; }
};

// Vulkan's numbers (gpu_device.h) as Metal's
MTLBlendFactor blend_factor(std::uint8_t f) {
    switch (f) {
    case 0: return MTLBlendFactorZero;
    case 1: return MTLBlendFactorOne;
    case 2: return MTLBlendFactorSourceColor;
    case 3: return MTLBlendFactorOneMinusSourceColor;
    case 4: return MTLBlendFactorDestinationColor;
    case 5: return MTLBlendFactorOneMinusDestinationColor;
    case 6: return MTLBlendFactorSourceAlpha;
    case 7: return MTLBlendFactorOneMinusSourceAlpha;
    case 8: return MTLBlendFactorDestinationAlpha;
    case 9: return MTLBlendFactorOneMinusDestinationAlpha;
    case 10: return MTLBlendFactorBlendColor;
    case 11: return MTLBlendFactorOneMinusBlendColor;
    case 12: return MTLBlendFactorBlendAlpha;
    case 13: return MTLBlendFactorOneMinusBlendAlpha;
    case 14: return MTLBlendFactorSourceAlphaSaturated;
    case 15: return MTLBlendFactorSource1Color;
    case 16: return MTLBlendFactorOneMinusSource1Color;
    case 17: return MTLBlendFactorSource1Alpha;
    case 18: return MTLBlendFactorOneMinusSource1Alpha;
    default: return MTLBlendFactorOne;
    }
}
MTLBlendOperation blend_op(std::uint8_t o) {
    switch (o) {
    case 1: return MTLBlendOperationSubtract;
    case 2: return MTLBlendOperationReverseSubtract;
    case 3: return MTLBlendOperationMin;
    case 4: return MTLBlendOperationMax;
    default: return MTLBlendOperationAdd;
    }
}
MTLCompareFunction compare(std::uint8_t vk_op) {  // (VkCompareOp: never, less, equal, less or equal, greater, not equal, ≥, always)
    static constexpr MTLCompareFunction k[] = {MTLCompareFunctionNever,   MTLCompareFunctionLess,     MTLCompareFunctionEqual,        MTLCompareFunctionLessEqual,
                                               MTLCompareFunctionGreater, MTLCompareFunctionNotEqual, MTLCompareFunctionGreaterEqual, MTLCompareFunctionAlways};
    return k[vk_op < 8 ? vk_op : 7];
}

class MetalGpuDevice final : public Device {
public:
    MetalGpuDevice(id<MTLDevice> d, id<MTLCommandQueue> q) : dev_(d), queue_(q) {}
    ~MetalGpuDevice() override { wait_idle(); }

    bool init(const ShaderTable& shaders, int slots, std::string& error) override;
    const Caps& caps() const override { return caps_; }
    const char* tag() const override { return "gpu-mtl"; }

    Buffer* make_buffer(BufferKind kind, std::uint64_t size) override {
        auto* b = new MBuf;
        b->kind = kind;
        b->buf = [dev_ newBufferWithLength:std::max<std::uint64_t>(size, 4) options:MTLResourceStorageModeShared];
        if (b->buf == nil) {
            delete b;
            return nullptr;
        }
        b->ptr = static_cast<std::uint8_t*>(b->buf.contents);
        b->size = size;
        return b;
    }
    void destroy(Buffer* b) override { delete static_cast<MBuf*>(b); }
    Image* make_image(ImageKind kind, std::uint32_t w, std::uint32_t h, std::uint32_t layers, std::uint32_t mips) override;
    void destroy(Image* im) override { delete static_cast<MImg*>(im); }
    Image* wrap_image(ImageKind kind, std::uint32_t w, std::uint32_t h, const void* native) override {
        if (native == nullptr || kind == ImageKind::Texture) return nullptr;
        auto* im = new MImg;
        im->kind = kind, im->w = w, im->h = h, im->wrapped = true;
        im->tex = (__bridge id<MTLTexture>)native;
        return im;
    }
    const void* picture(Image* mi) override {
        MImg& im = *mimg(mi);
        im.pic.texture = (__bridge void*)im.tex;
        return &im.pic;
    }

    void wait_slot(int slot) override {
        const auto i = static_cast<std::size_t>(slot);
        __strong id<MTLCommandBuffer>& c = slots_[i];
        if (c != nil) {
            [c waitUntilCompleted];
            Timing& t = timing_[i];
            if (t.timed && time_fn_ != nullptr && c.status == MTLCommandBufferStatusCompleted && c.GPUEndTime > 0)  // (the whole command buffer)
                time_fn_(time_user_, t.lane, t.name, c.GPUStartTime * 1000.0, c.GPUEndTime * 1000.0, t.submit_ms);
            t.timed = false;
        }
        c = nil;
    }
    void begin_slot(int slot) override {
        wait_slot(slot);
        slot_i_ = slot;
        cmd_ = [queue_ commandBuffer];
        external_ = false;
        timing_[static_cast<std::size_t>(slot)].timed = false;
    }
    void warm_pipelines(const PipeKey* keys, std::uint32_t n) override {
        for (std::uint32_t i = 0; i < n; ++i)
            for (std::uint8_t depth = 0; depth < 2; ++depth) {  // (an RGBA8 target, with and without depth)
                PipeKey k = keys[i];
                k.pad[0] = depth != 0 ? 0 : kNoDepth;
                pipeline(k);
            }
    }
    void set_gpu_time(GpuTimeFn fn, void* user) override { time_fn_ = fn, time_user_ = user; }
    void pass_begin(int lane, const char* name) override {  // (Metal times the command buffer: its first pass names it)
        Timing& t = timing_[static_cast<std::size_t>(slot_i_)];
        if (external_ || cmd_ == nil || t.timed) return;
        t.timed = true, t.lane = lane, t.name = name;
    }
    std::uint64_t submit_slot(int slot) override {
        end_encoders();
        timing_[static_cast<std::size_t>(slot)].submit_ms =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
        const auto t0 = std::chrono::steady_clock::now();
        [cmd_ commit];
        slots_[static_cast<std::size_t>(slot)] = cmd_;
        cmd_ = nil;
        return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
    }
    void wait_idle() override {
        for (int i = 0; i < static_cast<int>(slots_.size()); ++i) wait_slot(i);
    }
    void begin_external(const void* native_cmd, int slot, bool) override {
        slot_i_ = slot;
        cmd_ = (__bridge id<MTLCommandBuffer>)native_cmd;
        external_ = true;
    }
    void end_external() override {
        end_encoders();
        cmd_ = nil;
        external_ = false;
    }

    void upload_image(Image* im, std::uint32_t layer, std::uint32_t mip, const Buffer* src, std::uint64_t off) override {
        MImg& t = *mimg(im);
        const NSUInteger w = std::max(1u, t.w >> mip), h = std::max(1u, t.h >> mip), tb = texel_bytes(t.kind);
        [blit() copyFromBuffer:mbuf(src) sourceOffset:off sourceBytesPerRow:w * tb sourceBytesPerImage:w * h * tb sourceSize:MTLSizeMake(w, h, 1)
                     toTexture:t.tex destinationSlice:layer destinationLevel:mip destinationOrigin:MTLOriginMake(0, 0, 0)];
    }
    void upload_rect(Image* im, Rect r, const Buffer* src, std::uint64_t off) override {
        if (r.w == 0 || r.h == 0) return;
        const NSUInteger tb = texel_bytes(im->kind);
        [blit() copyFromBuffer:mbuf(src) sourceOffset:off sourceBytesPerRow:r.w * tb sourceBytesPerImage:r.w * r.h * tb sourceSize:MTLSizeMake(r.w, r.h, 1)
                     toTexture:mimg(im)->tex destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(static_cast<NSUInteger>(r.x), static_cast<NSUInteger>(r.y), 0)];
    }
    void clear_image(Image* im, const float rgba[4]) override;
    void clear_depth(Image* depth, float value) override;
    void copy_regions(Image* src, Image* dst, const CopyRegion* r, std::uint32_t n) override {
        for (std::uint32_t i = 0; i < n; ++i)
            [blit() copyFromTexture:mimg(src)->tex sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(static_cast<NSUInteger>(r[i].sx), static_cast<NSUInteger>(r[i].sy), 0)
                         sourceSize:MTLSizeMake(r[i].w, r[i].h, 1) toTexture:mimg(dst)->tex destinationSlice:0 destinationLevel:0
                  destinationOrigin:MTLOriginMake(static_cast<NSUInteger>(r[i].dx), static_cast<NSUInteger>(r[i].dy), 0)];
    }
    void blit_image(Image* src, Rect s, Image* dst, Rect d, bool linear) override;
    void read_image(Image* im, Buffer* dst, std::uint64_t off) override { read_rect(im, {0, 0, im->w, im->h}, dst, off); }
    void read_rect(Image* im, Rect r, Buffer* dst, std::uint64_t off) override {
        if (r.w == 0 || r.h == 0) return;
        const NSUInteger tb = texel_bytes(im->kind);
        [blit() copyFromTexture:mimg(im)->tex sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(static_cast<NSUInteger>(r.x), static_cast<NSUInteger>(r.y), 0)
                     sourceSize:MTLSizeMake(r.w, r.h, 1) toBuffer:mbuf(dst) destinationOffset:off destinationBytesPerRow:r.w * tb
          destinationBytesPerImage:r.w * r.h * tb];
    }
    void sample(Image*) override {}  // (Metal tracks the resources)
    // (Caps::color_formats) mips 1 .. from mip 0: the blit encoder's, its filter the driver's (a box in practice; Vulkan's linear
    // blits may differ in the last bits: docs/metal-facade.md section 2)
    void make_mips(Image* im) override {
        if (im != nullptr && im->mips > 1) [blit() generateMipmapsForTexture:mimg(im)->tex];
    }

    void dispatch(ShaderId cs, const Bindings& b, std::uint32_t gx, std::uint32_t gy, std::uint32_t gz) override;
    void barrier_compute_to_draw() override { end_encoders(); }  // (a new encoder: Metal orders the dispatches' writes before it)

    void begin_rendering(Image* target, Image* depth, const float* clear_rgba, const float* clear_depth) override;
    void end_rendering() override {
        if (render_ != nil) [render_ endEncoding];
        render_ = nil;
    }
    void set_viewport(float x, float y, float w, float h, float zmin, float zmax) override {
        [render_ setViewport:MTLViewport{x, y, w, h, zmin, zmax}];
    }
    void set_scissor(Rect r) override {
        [render_ setScissorRect:MTLScissorRect{static_cast<NSUInteger>(std::max(0, r.x)), static_cast<NSUInteger>(std::max(0, r.y)), r.w, r.h}];
    }
    bool draw(const PipeKey& k, const Bindings& b, std::uint32_t first, std::uint32_t count) override {
        if (!before_draw(k, b)) return false;
        [render_ drawPrimitives:prim(k) vertexStart:first vertexCount:count];
        return true;
    }
    bool draw_indexed(const PipeKey& k, const Bindings& b, const Buffer* ib, std::uint32_t first, std::uint32_t count, std::int32_t vbase) override {
        return draw_instanced(k, b, ib, first, count, vbase, 0, 1);
    }
    bool draw_instanced(const PipeKey& k, const Bindings& b, const Buffer* ib, std::uint32_t first, std::uint32_t count, std::int32_t vbase,
                        std::uint32_t first_inst, std::uint32_t ninst) override {
        if (!before_draw(k, b)) return false;
        if (ib != nullptr)
            [render_ drawIndexedPrimitives:prim(k) indexCount:count indexType:MTLIndexTypeUInt32 indexBuffer:mbuf(ib) indexBufferOffset:first * 4u
                             instanceCount:ninst baseVertex:vbase baseInstance:first_inst];
        else
            [render_ drawPrimitives:prim(k) vertexStart:first vertexCount:count instanceCount:ninst baseInstance:first_inst];
        return true;
    }
    bool draw_indirect(const PipeKey& k, const Bindings& b, const Buffer* cmds, std::uint64_t off, std::uint32_t n) override {
        if (cmds == nullptr || !before_draw(k, b)) return false;
        for (std::uint32_t i = 0; i < n; ++i)  // (VkDrawIndirectCommand and MTLDrawPrimitivesIndirectArguments: the same 16 bytes)
            [render_ drawPrimitives:prim(k) indirectBuffer:mbuf(cmds) indirectBufferOffset:off + i * 16u];
        return true;
    }

private:
    struct Module {
        id<MTLFunction> fn = nil;
        ShaderStage stage = ShaderStage::Vertex;
        MTLSize group = MTLSizeMake(1, 1, 1);
        id<MTLComputePipelineState> compute = nil;
    };
    static MTLPrimitiveType prim(const PipeKey& k) {
        static constexpr MTLPrimitiveType t[] = {MTLPrimitiveTypeTriangle, MTLPrimitiveTypeTriangleStrip, MTLPrimitiveTypeLine, MTLPrimitiveTypePoint};
        return t[k.topology < 4 ? k.topology : 0];
    }
    void end_encoders() {
        if (render_ != nil) [render_ endEncoding];
        if (blit_ != nil) [blit_ endEncoding];
        if (compute_ != nil) [compute_ endEncoding];
        render_ = nil, blit_ = nil, compute_ = nil;
    }
    id<MTLBlitCommandEncoder> blit() {
        if (blit_ == nil) {
            end_encoders();
            blit_ = [cmd_ blitCommandEncoder];
        }
        return blit_;
    }
    id<MTLSamplerState> sampler(const Sampler& s);
    id<MTLRenderPipelineState> pipeline(const PipeKey& k);
    id<MTLDepthStencilState> depth_state(const PipeKey& k);
    template <class Enc>
    void bind_common(Enc enc, const Bindings& b, bool vertex);
    bool before_draw(const PipeKey& k, const Bindings& b);
    void fill(MImg& im, bool depth, const float* rgba, float z);
    id<MTLRenderPipelineState> blit_pipe(std::uint8_t format);

    id<MTLDevice> dev_;
    id<MTLCommandQueue> queue_;
    Caps caps_;
    std::unordered_map<ShaderId, Module> modules_;
    std::unordered_map<PipeKey, id<MTLRenderPipelineState>, KeyHash, KeyEq> pipes_;
    std::unordered_map<std::uint32_t, id<MTLDepthStencilState>> depth_states_;
    std::uint64_t render_inline_id_ = 0;  // (Bindings::inline_id) the inline data's id the render encoder has, 0 none
    std::array<id<MTLSamplerState>, 16> samplers_{};
    std::vector<id<MTLCommandBuffer>> slots_;
    id<MTLCommandBuffer> cmd_ = nil;
    id<MTLRenderCommandEncoder> render_ = nil;
    id<MTLBlitCommandEncoder> blit_ = nil;
    id<MTLComputeCommandEncoder> compute_ = nil;
    MImg* target_ = nullptr;
    MImg* depth_ = nullptr;
    MImg* white_ = nullptr;  // (no texture)
    MImg* blank_ = nullptr;  // (no frame)
    id<MTLRenderPipelineState> blit_pipes_[4] = {nil, nil, nil, nil};  // (blit_image's, by the destination's format: blit_pipe)
    id<MTLFunction> blit_vs_ = nil, blit_fs_ = nil;
    std::uint8_t rt_key_ = 0;  // (the rendering's formats, a pipeline key's pad[0]: begin_rendering's)
    int slot_i_ = 0;
    bool external_ = false;
    std::vector<VertexLayout> layouts_;
    struct Timing {
        bool timed = false;
        int lane = 0;
        const char* name = nullptr;
        double submit_ms = 0;
    };
    std::array<Timing, kMaxSlots> timing_{};
    GpuTimeFn time_fn_ = nullptr;
    void* time_user_ = nullptr;
};

bool MetalGpuDevice::init(const ShaderTable& shaders, int slots, std::string& error) {
    if (slots < 1 || slots > kMaxSlots) {
        error = "init: 1 .. kMaxSlots slots";
        return false;
    }
    slots_.assign(static_cast<std::size_t>(slots), nil);
    caps_.dst_read = [dev_ supportsFamily:MTLGPUFamilyApple1];  // (framebuffer fetch: Apple's GPUs)
    caps_.indexed = caps_.instanced = caps_.indirect = caps_.compute = true;
    caps_.provoking_last = false;  // (Metal's flat shading takes its own vertex; to measure against rac2's tie.metal)
    caps_.timestamps = true;  // (a command buffer's GPUStartTime / GPUEndTime: one segment a slot)
    caps_.dynamic_depth = true;  // (the depth's state its own object, depth_state: never in the pipeline's key)
    caps_.max_image = 16384;
    caps_.color_formats = true;   // (RGBA16F, R8, RG16F: renderable, filterable and blendable on every Metal GPU)
    caps_.target_picture = true;  // (picture() of a Target: its texture)
    layouts_.assign(shaders.layouts, shaders.layouts + shaders.layout_count);
    for (std::uint32_t i = 0; i < shaders.count; ++i) {
        const ShaderBlob& sb = shaders.blobs[i];
        NSError* err = nil;
        NSString* src = [[NSString alloc] initWithBytes:sb.code length:static_cast<NSUInteger>(sb.size) encoding:NSUTF8StringEncoding];
        id<MTLLibrary> lib = src != nil ? [dev_ newLibraryWithSource:src options:[MTLCompileOptions new] error:&err] : nil;
        id<MTLFunction> fn = lib != nil ? [lib newFunctionWithName:@(sb.entry != nullptr ? sb.entry : "main")] : nil;
        if (fn == nil || modules_.count(sb.id) != 0) {
            error = "shader " + std::to_string(sb.id) + ": " + (err != nil ? std::string(err.localizedDescription.UTF8String) : "no function, or twice in the table");
            return false;
        }
        Module m;
        m.fn = fn;
        m.stage = sb.stage;
        m.group = MTLSizeMake(sb.group[0], sb.group[1], sb.group[2]);
        modules_.emplace(sb.id, m);
    }
    NSError* err = nil;
    id<MTLLibrary> lib = [dev_ newLibraryWithSource:@(kInternalMsl) options:[MTLCompileOptions new] error:&err];
    blit_vs_ = lib != nil ? [lib newFunctionWithName:@"blit_vert"] : nil;
    blit_fs_ = lib != nil ? [lib newFunctionWithName:@"blit_frag"] : nil;
    white_ = mimg(make_image(ImageKind::Texture, 1, 1, 1, 1));
    blank_ = mimg(make_image(ImageKind::Picture, 1, 1, 1, 1));
    if (blit_pipe(0) == nil || white_ == nullptr || blank_ == nullptr) {
        error = std::string("the device's own objects: ") + (err != nil ? err.localizedDescription.UTF8String : "?");
        return false;
    }
    const std::uint32_t white = 0xffffffffu, black = 0xff000000u;
    [white_->tex replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 slice:0 withBytes:&white bytesPerRow:4 bytesPerImage:4];
    [blank_->tex replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 slice:0 withBytes:&black bytesPerRow:4 bytesPerImage:4];
    return true;
}

Image* MetalGpuDevice::make_image(ImageKind kind, std::uint32_t w, std::uint32_t h, std::uint32_t layers, std::uint32_t mips) {
    if (kind != ImageKind::Target && kind != ImageKind::Depth && kind != ImageKind::Texture && kind != ImageKind::Picture && !color_kind(kind))
        return nullptr;
    auto* im = new MImg;
    im->kind = kind, im->w = w, im->h = h;
    im->layers = kind == ImageKind::Texture ? std::max(1u, layers) : 1;
    im->mips = kind == ImageKind::Texture || color_kind(kind) ? std::max(1u, mips) : 1;
    MTLTextureDescriptor* td = [MTLTextureDescriptor new];
    td.textureType = kind == ImageKind::Texture ? MTLTextureType2DArray : MTLTextureType2D;
    td.pixelFormat = kind == ImageKind::Depth ? MTLPixelFormatDepth32Float : kColorFormats[format_index(kind)];
    td.width = w;
    td.height = h;
    td.arrayLength = im->layers;
    td.mipmapLevelCount = im->mips;
    td.storageMode = kind == ImageKind::Texture || kind == ImageKind::Picture ? MTLStorageModeShared : MTLStorageModePrivate;
#if TARGET_OS_OSX
    if (td.storageMode == MTLStorageModeShared && !dev_.hasUnifiedMemory) td.storageMode = MTLStorageModeManaged;
#endif
    td.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
    im->tex = [dev_ newTextureWithDescriptor:td];
    if (im->tex == nil) {
        delete im;
        return nullptr;
    }
    if (kind == ImageKind::Texture && im->layers == 1)
        im->tex2d = [im->tex newTextureViewWithPixelFormat:MTLPixelFormatRGBA8Unorm textureType:MTLTextureType2D levels:NSMakeRange(0, im->mips)
                                                    slices:NSMakeRange(0, 1)];
    return im;
}

void MetalGpuDevice::fill(MImg& im, bool depth, const float* rgba, float z) {  // (a render pass that only clears)
    end_encoders();
    for (std::uint32_t layer = 0; layer < im.layers; ++layer)
        for (std::uint32_t mip = 0; mip < im.mips; ++mip) {
            MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
            if (depth) {
                rp.depthAttachment.texture = im.tex;
                rp.depthAttachment.loadAction = MTLLoadActionClear;
                rp.depthAttachment.storeAction = MTLStoreActionStore;
                rp.depthAttachment.clearDepth = z;
            } else {
                rp.colorAttachments[0].texture = im.tex;
                rp.colorAttachments[0].slice = layer;
                rp.colorAttachments[0].level = mip;
                rp.colorAttachments[0].loadAction = MTLLoadActionClear;
                rp.colorAttachments[0].storeAction = MTLStoreActionStore;
                rp.colorAttachments[0].clearColor = MTLClearColorMake(rgba[0], rgba[1], rgba[2], rgba[3]);
            }
            [[cmd_ renderCommandEncoderWithDescriptor:rp] endEncoding];
        }
}

void MetalGpuDevice::clear_image(Image* im, const float rgba[4]) {
    if (im->kind == ImageKind::Depth) return clear_depth(im, rgba[0]);
    fill(*mimg(im), false, rgba, 0);
}

void MetalGpuDevice::clear_depth(Image* im, float value) { fill(*mimg(im), true, nullptr, value); }

void MetalGpuDevice::blit_image(Image* ms, Rect s, Image* md, Rect d, bool linear) {
    if (s.w == 0 || s.h == 0 || d.w == 0 || d.h == 0) return;
    MImg &src = *mimg(ms), &dst = *mimg(md);
    if (s.w == d.w && s.h == d.h) {
        const CopyRegion r{s.x, s.y, d.x, d.y, s.w, s.h};
        return copy_regions(ms, md, &r, 1);
    }
    end_encoders();
    MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
    rp.colorAttachments[0].texture = dst.tex;
    rp.colorAttachments[0].loadAction = MTLLoadActionLoad;
    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> e = [cmd_ renderCommandEncoderWithDescriptor:rp];
    id<MTLRenderPipelineState> bp = blit_pipe(format_index(dst.kind));
    if (bp == nil) {
        [e endEncoding];
        return;
    }
    [e setRenderPipelineState:bp];
    [e setViewport:MTLViewport{static_cast<double>(d.x), static_cast<double>(d.y), static_cast<double>(d.w), static_cast<double>(d.h), 0, 1}];
    [e setScissorRect:MTLScissorRect{static_cast<NSUInteger>(d.x), static_cast<NSUInteger>(d.y), d.w, d.h}];
    const BlitPush p{{static_cast<float>(d.x), static_cast<float>(d.y)},
                     {static_cast<float>(d.w), static_cast<float>(d.h)},
                     {static_cast<float>(s.x), static_cast<float>(s.y)},
                     {static_cast<float>(s.w), static_cast<float>(s.h)},
                     {static_cast<float>(src.w), static_cast<float>(src.h)}};
    [e setFragmentBytes:&p length:sizeof p atIndex:0];
    [e setFragmentTexture:src.tex atIndex:0];
    Sampler sm;
    sm.linear = linear ? 1 : 0;
    [e setFragmentSamplerState:sampler(sm) atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [e endEncoding];
}

id<MTLRenderPipelineState> MetalGpuDevice::blit_pipe(std::uint8_t format) {
    __strong id<MTLRenderPipelineState>& p = blit_pipes_[format & 3u];
    if (p != nil || blit_vs_ == nil || blit_fs_ == nil) return p;
    MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = blit_vs_;
    pd.fragmentFunction = blit_fs_;
    pd.colorAttachments[0].pixelFormat = kColorFormats[format & 3u];
    NSError* err = nil;
    p = [dev_ newRenderPipelineStateWithDescriptor:pd error:&err];
    return p;
}

id<MTLSamplerState> MetalGpuDevice::sampler(const Sampler& s) {
    const unsigned i = (s.linear ? 1u : 0u) | (s.mip_linear ? 2u : 0u) | (s.clamp_u ? 4u : 0u) | (s.clamp_v ? 8u : 0u);
    __strong id<MTLSamplerState>& p = samplers_[i];
    if (p != nil) return p;
    MTLSamplerDescriptor* sd = [MTLSamplerDescriptor new];
    sd.minFilter = sd.magFilter = s.linear ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest;
    sd.mipFilter = s.mip_linear ? MTLSamplerMipFilterLinear : MTLSamplerMipFilterNearest;
    sd.sAddressMode = s.clamp_u ? MTLSamplerAddressModeClampToEdge : MTLSamplerAddressModeRepeat;
    sd.tAddressMode = s.clamp_v ? MTLSamplerAddressModeClampToEdge : MTLSamplerAddressModeRepeat;
    p = [dev_ newSamplerStateWithDescriptor:sd];
    return p;
}

id<MTLRenderPipelineState> MetalGpuDevice::pipeline(const PipeKey& k) {
    if (auto it = pipes_.find(k); it != pipes_.end()) return it->second;
    id<MTLRenderPipelineState> p = nil;
    const auto vs = modules_.find(k.vs), fs = modules_.find(k.fs);
    if (vs != modules_.end() && fs != modules_.end() && vs->second.stage == ShaderStage::Vertex && fs->second.stage == ShaderStage::Fragment &&
        k.vertex_layout <= layouts_.size() && !(k.provoking_last && !caps_.provoking_last) && !(k.reads_target && !caps_.dst_read)) {
        MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
        pd.vertexFunction = vs->second.fn;
        pd.fragmentFunction = fs->second.fn;
        MTLRenderPipelineColorAttachmentDescriptor* ca = pd.colorAttachments[0];
        ca.pixelFormat = kColorFormats[k.pad[0] & 3u];
        ca.blendingEnabled = k.blend != 0;
        ca.sourceRGBBlendFactor = blend_factor(k.src);
        ca.destinationRGBBlendFactor = blend_factor(k.dst);
        ca.sourceAlphaBlendFactor = blend_factor(k.src_a);
        ca.destinationAlphaBlendFactor = blend_factor(k.dst_a);
        ca.rgbBlendOperation = blend_op(k.blend_op);
        ca.alphaBlendOperation = blend_op(k.alpha_op != 0 ? static_cast<std::uint8_t>(k.alpha_op - 1) : k.blend_op);
        ca.writeMask = ((k.write_mask & 1) ? MTLColorWriteMaskRed : 0) | ((k.write_mask & 2) ? MTLColorWriteMaskGreen : 0) |
                       ((k.write_mask & 4) ? MTLColorWriteMaskBlue : 0) | ((k.write_mask & 8) ? MTLColorWriteMaskAlpha : 0);
        pd.depthAttachmentPixelFormat = (k.pad[0] & kNoDepth) == 0 ? MTLPixelFormatDepth32Float : MTLPixelFormatInvalid;
        if (k.vertex_layout != 0) {
            static constexpr MTLVertexFormat kFmt[] = {MTLVertexFormatFloat,      MTLVertexFormatFloat2, MTLVertexFormatFloat3, MTLVertexFormatFloat4,
                                                       MTLVertexFormatUChar4Normalized, MTLVertexFormatUInt, MTLVertexFormatUInt2, MTLVertexFormatUInt4};
            const VertexLayout& L = layouts_[k.vertex_layout - 1u];
            MTLVertexDescriptor* vd = [MTLVertexDescriptor vertexDescriptor];
            for (int i = 0; i < std::min<int>(L.count, kVertexAttrs); ++i) {
                vd.attributes[L.attrs[i].location].format = kFmt[static_cast<std::size_t>(L.attrs[i].format) & 7u];
                vd.attributes[L.attrs[i].location].offset = L.attrs[i].offset;
                vd.attributes[L.attrs[i].location].bufferIndex = kMetalVertexBuffer + (L.stride1 != 0 && L.attrs[i].stream == 1 ? 1 : 0);
            }
            vd.layouts[kMetalVertexBuffer].stride = L.stride;
            vd.layouts[kMetalVertexBuffer].stepFunction = MTLVertexStepFunctionPerVertex;
            if (L.stride1 != 0) {
                vd.layouts[kMetalVertexBuffer + 1].stride = L.stride1;
                vd.layouts[kMetalVertexBuffer + 1].stepFunction = L.instance1 != 0 ? MTLVertexStepFunctionPerInstance : MTLVertexStepFunctionPerVertex;
            }
            pd.vertexDescriptor = vd;
        }
        NSError* err = nil;
        p = [dev_ newRenderPipelineStateWithDescriptor:pd error:&err];
        if (p == nil) std::fprintf(stderr, "[gpu-mtl] pipeline: %s\n", err != nil ? err.localizedDescription.UTF8String : "?");
    } else {
        std::fprintf(stderr, "[gpu-mtl] a pipeline this device cannot make (shaders %u, %u)\n", static_cast<unsigned>(k.vs), static_cast<unsigned>(k.fs));
    }
    // (with and without a depth attachment the pipelines differ: keyed apart below by the rendering in progress)
    pipes_.emplace(k, p);
    return p;
}

id<MTLDepthStencilState> MetalGpuDevice::depth_state(const PipeKey& k) {
    const std::uint32_t key = static_cast<std::uint32_t>(k.depth_test) | static_cast<std::uint32_t>(k.depth_write) << 8;
    __strong id<MTLDepthStencilState>& s = depth_states_[key];
    if (s == nil) {
        MTLDepthStencilDescriptor* dd = [MTLDepthStencilDescriptor new];
        dd.depthCompareFunction = k.depth_test != 0 ? compare(static_cast<std::uint8_t>(k.depth_test - 1)) : MTLCompareFunctionAlways;
        dd.depthWriteEnabled = k.depth_write != 0;
        s = [dev_ newDepthStencilStateWithDescriptor:dd];
    }
    return s;
}

template <class Enc>
void MetalGpuDevice::bind_common(Enc enc, const Bindings& b, bool vertex) {
    const MImg* tex = b.texture != nullptr ? mimg(b.texture) : white_;
    const MImg* fr = b.frame != nullptr ? mimg(b.frame) : blank_;
    id<MTLTexture> frt = fr->tex2d != nil ? fr->tex2d : fr->tex;  // (a one-layer Texture: its 2D view)
    const MImg* fr1 = b.frame1 != nullptr ? mimg(b.frame1) : blank_;  // (Bindings::frame1, binding 11: texture and sampler 2)
    id<MTLTexture> fr1t = fr1->tex2d != nil ? fr1->tex2d : fr1->tex;
    for (int i = 0; i < kBuffers; ++i) {
        id<MTLBuffer> mb = b.buffers[i] != nullptr ? mbuf(b.buffers[i]) : nil;
        const NSUInteger off = b.buffers[i] != nullptr ? b.offsets[i] : 0;
        if constexpr (std::is_same_v<Enc, id<MTLComputeCommandEncoder>>) {
            [enc setBuffer:mb offset:off atIndex:static_cast<NSUInteger>(i)];
        } else {
            if (vertex) [enc setVertexBuffer:mb offset:off atIndex:static_cast<NSUInteger>(i)];
            [enc setFragmentBuffer:mb offset:off atIndex:static_cast<NSUInteger>(i)];
        }
    }
    const std::uint8_t zero[16] = {};
    const void* push = b.push_size != 0 ? static_cast<const void*>(b.push) : zero;
    const NSUInteger push_len = b.push_size != 0 ? std::min(b.push_size, kPushBytes) : sizeof zero;
    const void* inl = b.inline_size != 0 ? b.inline_data : zero;
    const NSUInteger inl_len = b.inline_size != 0 ? std::min(b.inline_size, kInlineBytes) : sizeof zero;
    if constexpr (std::is_same_v<Enc, id<MTLComputeCommandEncoder>>) {
        [enc setBytes:push length:push_len atIndex:kPushIndex];
        [enc setBytes:inl length:inl_len atIndex:kInlineIndex];
        [enc setTexture:tex->tex atIndex:0];
        [enc setTexture:frt atIndex:1];
        [enc setTexture:fr1t atIndex:2];
        [enc setSamplerState:sampler(b.frame1_sampler) atIndex:2];
        [enc setSamplerState:sampler(b.sampler) atIndex:0];
        [enc setSamplerState:sampler(b.frame_sampler) atIndex:1];
    } else {
        [enc setVertexBytes:push length:push_len atIndex:kPushIndex];
        [enc setFragmentBytes:push length:push_len atIndex:kPushIndex];
        if (b.inline_size == 0 || b.inline_id == 0 || b.inline_id != render_inline_id_) {
            [enc setVertexBytes:inl length:inl_len atIndex:kInlineIndex];
            [enc setFragmentBytes:inl length:inl_len atIndex:kInlineIndex];
            render_inline_id_ = b.inline_size != 0 ? b.inline_id : 0;
        }
        [enc setFragmentTexture:tex->tex atIndex:0];
        [enc setFragmentTexture:frt atIndex:1];
        [enc setFragmentTexture:fr1t atIndex:2];
        [enc setFragmentSamplerState:sampler(b.frame1_sampler) atIndex:2];
        [enc setFragmentSamplerState:sampler(b.sampler) atIndex:0];
        [enc setFragmentSamplerState:sampler(b.frame_sampler) atIndex:1];
        [enc setBlendColorRed:b.blend_const green:b.blend_const blue:b.blend_const alpha:b.blend_const];
    }
}

void MetalGpuDevice::dispatch(ShaderId cs, const Bindings& b, std::uint32_t gx, std::uint32_t gy, std::uint32_t gz) {
    auto it = modules_.find(cs);
    if (it == modules_.end() || it->second.stage != ShaderStage::Compute) {
        std::fprintf(stderr, "[gpu-mtl] compute shader %u: not in the table\n", static_cast<unsigned>(cs));
        return;
    }
    Module& m = it->second;
    if (m.compute == nil) {
        NSError* err = nil;
        m.compute = [dev_ newComputePipelineStateWithFunction:m.fn error:&err];
        if (m.compute == nil) return;
    }
    if (compute_ == nil) {
        end_encoders();
        compute_ = [cmd_ computeCommandEncoder];
    }
    [compute_ setComputePipelineState:m.compute];
    bind_common(compute_, b, false);
    [compute_ dispatchThreadgroups:MTLSizeMake(gx, gy, gz) threadsPerThreadgroup:m.group];
}

void MetalGpuDevice::begin_rendering(Image* mt, Image* md, const float* clear_rgba, const float* clear_depth) {
    end_encoders();
    target_ = mimg(mt);
    depth_ = md != nullptr ? mimg(md) : nullptr;
    rt_key_ = static_cast<std::uint8_t>(format_index(target_->kind) | (depth_ == nullptr ? kNoDepth : 0));
    MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
    rp.colorAttachments[0].texture = target_->tex;
    rp.colorAttachments[0].loadAction = clear_rgba != nullptr ? MTLLoadActionClear : MTLLoadActionLoad;
    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    if (clear_rgba != nullptr) rp.colorAttachments[0].clearColor = MTLClearColorMake(clear_rgba[0], clear_rgba[1], clear_rgba[2], clear_rgba[3]);
    if (depth_ != nullptr) {
        rp.depthAttachment.texture = depth_->tex;
        rp.depthAttachment.loadAction = clear_depth != nullptr ? MTLLoadActionClear : MTLLoadActionLoad;
        rp.depthAttachment.storeAction = MTLStoreActionStore;
        if (clear_depth != nullptr) rp.depthAttachment.clearDepth = *clear_depth;
    }
    render_ = [cmd_ renderCommandEncoderWithDescriptor:rp];
    render_inline_id_ = 0;
    set_viewport(0, 0, static_cast<float>(target_->w), static_cast<float>(target_->h), 0, 1);
    set_scissor({0, 0, target_->w, target_->h});
}

bool MetalGpuDevice::before_draw(const PipeKey& k, const Bindings& b) {
    if (render_ == nil) return false;
    PipeKey key = k;
    key.pad[0] = rt_key_;  // (the rendering's formats: begin_rendering's, part of the pipeline's key here)
    key.depth_test = key.depth_write = 0;    // (the depth's state: depth_state's, Caps::dynamic_depth)
    id<MTLRenderPipelineState> p = pipeline(key);
    if (p == nil) return false;
    [render_ setRenderPipelineState:p];
    [render_ setDepthStencilState:depth_state(k)];
    [render_ setCullMode:k.cull == 1 ? MTLCullModeBack : k.cull == 2 ? MTLCullModeFront : MTLCullModeNone];
    [render_ setFrontFacingWinding:MTLWindingCounterClockwise];
    bind_common(render_, b, true);
    if (k.vertex_layout != 0) {
        const bool two = layouts_[k.vertex_layout - 1u].stride1 != 0;
        if (b.vertices == nullptr || (two && b.vertices1 == nullptr)) return false;
        [render_ setVertexBuffer:mbuf(b.vertices) offset:b.vertex_offset atIndex:kMetalVertexBuffer];
        if (two) [render_ setVertexBuffer:mbuf(b.vertices1) offset:b.vertex_offset1 atIndex:kMetalVertexBuffer + 1];
    }
    return true;
}

}  // namespace

std::unique_ptr<rac::gpu::Device> create_gpu_device(void* device, void* queue) {
    if (device == nullptr || queue == nullptr) return nullptr;
    return std::make_unique<MetalGpuDevice>((__bridge id<MTLDevice>)device, (__bridge id<MTLCommandQueue>)queue);
}

}  // namespace rac::mtl
