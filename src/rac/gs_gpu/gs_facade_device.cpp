// The GS core's device (gs_device.h) on rac::gpu::Device, call by call: the core's pure GS (no MRP, no ties, no tfrags) on any
// device the facade has (docs/gs.md sections 9 and 10).
//
// One source for two cores: the engine's (rac::gs_gpu, the default) and, in tests/gs's G2b, rac2's own (gs_device.h is the same
// at 9883cd7): RAC_GS_GPU_DEVICE_NS names the namespace whose GsDevice this implements (its make_device then in <it>::facade),
// defined, with that GsDevice declared, by the file that includes this one (tests/gs/rac2_facade_device.cpp).
//
// The mapping:
//   images     Target, Copy: Target; Depth: Depth; Texture: a one-layer Texture; Present: Picture (the MRP's kinds: none)
//   buffers    the same kinds
//   slots      the same calls
//   draw       GsDrawKey.pipe's blend fields and its shader bits -> PipeKey (blend, blend_op, src, dst; alpha one / zero, add, as
//              rac2's pipelines; write_mask; vs / fs by kGsPipeFetch / kGsPipeDst / kGsPipeEarlyZ); cmp + 1 -> depth_test (rac2's
//              test is always on, its compare dynamic), dwrite; pad & 1 -> reads_target; push -> Bindings::push (GsPush, 96
//              bytes); the CLUT -> inline_data; tex -> frame (sampled linear and clamped, as rac2's one sampler), none when the
//              texture is the target itself (gs_fetch.frag reads its pixel); bconst -> blend_const; the scissor -> set_scissor
//   upload_texture   rac2 records it into a command buffer run before the slot's (a texture uploaded while a rendering is open);
//              the facade records in order: the rendering is ended, the texture uploaded and sampled, the rendering begun again
//              (loaded). The core never re-uploads a texture a draw of the same slot used before, so the order is the same picture.
//   upload_rows / read_rows   upload_rect / read_rect, through the copy and blit_image (nearest) at another scale
//   copy_regions, present_copy, present_upload, clear_texture, clear_depth, read_image   copy_regions, clear_image, upload_rect, sample
#include <rac/facade/gpu_device.h>

#ifndef RAC_GS_GPU_DEVICE_NS
#define RAC_GS_GPU_DEVICE_NS rac::gs_gpu
#include <rac/gs_gpu/gs_facade_device.h>
#else
namespace RAC_GS_GPU_DEVICE_NS::facade {
enum : rac::gpu::ShaderId { kVert = 1, kFrag = 2, kEarly = 3, kFetch = 4, kDst = 5 };  // (gs_facade_device.h's)
}
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace RAC_GS_GPU_DEVICE_NS::facade {  // (rac::gs_gpu::facade; the test's rac2::render::facade)

namespace R = RAC_GS_GPU_DEVICE_NS;
namespace G = rac::gpu;

namespace {

struct ABuf final : R::GsBuffer {
    G::Buffer* b = nullptr;
};
struct AImg final : R::GsImage {
    G::Image* im = nullptr;
};
G::Buffer* fb(const R::GsBuffer* b) { return static_cast<const ABuf*>(b)->b; }
G::Image* fi(R::GsImage* i) { return i != nullptr ? static_cast<AImg*>(i)->im : nullptr; }

class FacadeGsDevice final : public R::GsDevice {
public:
    FacadeGsDevice(G::Device& d, std::vector<G::ShaderBlob> blobs) : d_(d), blobs_(std::move(blobs)) {}

    bool init(bool, bool, std::string& error) override {  // (ties asked for or not: caps().tie stays false)
        G::VertexLayout l;  // (GsVertex: gs_vert.glsl's inputs)
        l.stride = sizeof(R::GsVertex);
        l.count = 5;
        l.attrs[0] = {0, G::VertexFormat::F32x2, 0};
        l.attrs[1] = {1, G::VertexFormat::U32x1, 8};
        l.attrs[2] = {2, G::VertexFormat::U8x4Norm, 12};
        l.attrs[3] = {3, G::VertexFormat::F32x3, 16};
        l.attrs[4] = {4, G::VertexFormat::F32x1, 28};
        layout_ = l;
        G::ShaderTable t{blobs_.data(), static_cast<std::uint32_t>(blobs_.size()), &layout_, 1};
        if (!d_.init(t, R::kGsSlots, error)) return false;
        caps_.fetch = caps_.dst_read = d_.caps().dst_read;
        caps_.palette = true;
        caps_.early_z = true;
        caps_.indexed = d_.caps().indexed;
        return true;
    }
    const R::GsCaps& caps() const override { return caps_; }
    const char* tag() const override { return "gs-facade"; }

    R::GsBuffer* make_buffer(R::GsBufferKind kind, std::uint64_t size) override {
        G::BufferKind k = G::BufferKind::Storage;
        switch (kind) {
        case R::GsBufferKind::Vertex: k = G::BufferKind::Vertex; break;
        case R::GsBufferKind::Staging: k = G::BufferKind::Staging; break;
        case R::GsBufferKind::Storage: k = G::BufferKind::Storage; break;
        case R::GsBufferKind::Readback: k = G::BufferKind::Readback; break;
        case R::GsBufferKind::Index: k = G::BufferKind::Index; break;
        }
        G::Buffer* b = d_.make_buffer(k, size);
        if (b == nullptr) return nullptr;
        auto* a = new ABuf;
        a->b = b;
        a->ptr = b->ptr;
        a->size = b->size;
        return a;
    }
    void destroy(R::GsBuffer* b) override {
        if (b == nullptr) return;
        d_.destroy(fb(b));
        delete static_cast<ABuf*>(b);
    }
    R::GsImage* make_image(R::GsImageKind kind, std::uint32_t w, std::uint32_t h) override {
        G::ImageKind k;
        switch (kind) {
        case R::GsImageKind::Target:
        case R::GsImageKind::Copy: k = G::ImageKind::Target; break;
        case R::GsImageKind::Depth: k = G::ImageKind::Depth; break;
        case R::GsImageKind::Texture: k = G::ImageKind::Texture; break;
        case R::GsImageKind::Present: k = G::ImageKind::Picture; break;
        default: return nullptr;  // (the MRP's)
        }
        G::Image* im = d_.make_image(k, w, h, 1, 1);
        if (im == nullptr) return nullptr;
        auto* a = new AImg;
        a->im = im;
        a->kind = kind;
        a->w = w;
        a->h = h;
        return a;
    }
    void destroy(R::GsImage* im) override {
        if (im == nullptr) return;
        d_.destroy(fi(im));
        delete static_cast<AImg*>(im);
    }
    const void* picture(R::GsImage* present) override { return d_.picture(fi(present)); }
    bool set_tie_buffers(int, R::GsBuffer*, R::GsBuffer*, R::GsBuffer*) override { return false; }
    void use_tie(bool) override {}

    void wait_slot(int slot) override { d_.wait_slot(slot); }
    void begin_slot(int slot) override { d_.begin_slot(slot); }
    std::uint64_t submit_slot(int slot) override { return d_.submit_slot(slot); }
    void wait_idle() override { d_.wait_idle(); }

    void clear_texture(R::GsImage* tex) override {
        const float black[4] = {0, 0, 0, 0};
        d_.clear_image(fi(tex), black);
        d_.sample(fi(tex));
    }
    void clear_depth(R::GsImage* depth) override { d_.clear_depth(fi(depth), 0.0f); }
    void upload_rows(R::GsImage* target, R::GsImage* copy, const R::GsBuffer* src, std::uint64_t off, std::uint32_t w, std::uint32_t y0,
                     std::uint32_t y1, float sx, float sy) override {
        const std::uint32_t h = y1 - y0;
        if (sx == 1.0f && sy == 1.0f) {
            d_.upload_rect(fi(target), {0, static_cast<std::int32_t>(y0), w, h}, fb(src), off);
            return;
        }
        // through the copy (unscaled, at its top), blitted up
        d_.upload_rect(fi(copy), {0, 0, w, h}, fb(src), off);
        const auto cw = static_cast<std::int32_t>(target->w), ch = static_cast<std::int32_t>(target->h);
        const std::int32_t dy0 = std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y0) * sy)), 0, ch);
        const std::int32_t dx1 = std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(w) * sx)), 0, cw);
        const std::int32_t dy1 = std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y1) * sy)), 0, ch);
        d_.blit_image(fi(copy), {0, 0, w, h}, fi(target), {0, dy0, static_cast<std::uint32_t>(dx1), static_cast<std::uint32_t>(dy1 - dy0)}, false);
    }
    void copy_regions(R::GsImage* target, R::GsImage* copy, const std::vector<R::GsRect>& regions) override {
        std::vector<G::CopyRegion> r(regions.size());
        for (std::size_t i = 0; i < regions.size(); ++i) r[i] = {regions[i].x, regions[i].y, regions[i].x, regions[i].y, regions[i].w, regions[i].h};
        if (!r.empty()) d_.copy_regions(fi(target), fi(copy), r.data(), static_cast<std::uint32_t>(r.size()));
        d_.sample(fi(copy));
    }
    void read_rows(R::GsImage* target, R::GsImage* copy, std::uint32_t w, std::uint32_t y0, std::uint32_t y1, float sx, float sy, R::GsBuffer* dst) override {
        G::Image* src = fi(target);
        if (sx != 1.0f || sy != 1.0f) {  // down to 1x through the copy
            const auto cw = static_cast<std::int32_t>(target->w), ch = static_cast<std::int32_t>(target->h);
            const std::int32_t sy0 = std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y0) * sy)), 0, ch);
            const std::int32_t sx1 = std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(w) * sx)), 0, cw);
            const std::int32_t sy1 = std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y1) * sy)), 0, ch);
            d_.blit_image(src, {0, sy0, static_cast<std::uint32_t>(sx1), static_cast<std::uint32_t>(sy1 - sy0)}, fi(copy),
                          {0, static_cast<std::int32_t>(y0), w, y1 - y0}, false);
            src = fi(copy);
        }
        d_.read_rect(src, {0, static_cast<std::int32_t>(y0), w, y1 - y0}, fb(dst), 0);
    }
    void upload_texture(R::GsImage* tex, const R::GsBuffer* src, std::uint64_t off) override {
        const bool open = rendering_;
        if (open) d_.end_rendering();
        d_.upload_image(fi(tex), 0, 0, fb(src), off);
        d_.sample(fi(tex));
        if (open) resume();
    }
    void begin_rendering(R::GsImage* target, R::GsImage* depth) override {
        target_ = target;
        depth_ = depth;
        resume();
    }
    void end_rendering() override {
        d_.end_rendering();
        rendering_ = false;
    }
    bool draw(const R::GsDrawKey& k, const R::GsBuffer* vb, std::uint32_t first, std::uint32_t count, const std::uint32_t* pal) override {
        G::PipeKey pk;
        G::Bindings b;
        if (!key(k, vb, pal, pk, b)) return false;
        d_.set_scissor({k.sc.x, k.sc.y, k.sc.w, k.sc.h});
        return d_.draw(pk, b, first, count);
    }
    bool draw_indexed(const R::GsDrawKey& k, const R::GsBuffer* vb, const R::GsBuffer* ib, std::uint32_t first, std::uint32_t count,
                      const std::uint32_t* pal) override {
        G::PipeKey pk;
        G::Bindings b;
        if (!key(k, vb, pal, pk, b)) return false;
        d_.set_scissor({k.sc.x, k.sc.y, k.sc.w, k.sc.h});
        return d_.draw_indexed(pk, b, fb(ib), first, count, 0);
    }
    void present_copy(R::GsImage* target, R::GsImage* shown, std::int32_t sx, std::int32_t sy, std::int32_t w, std::int32_t h) override {
        const float black[4] = {0, 0, 0, 0};
        d_.clear_image(fi(shown), black);
        if (w > 0 && h > 0) {
            const G::CopyRegion r{sx, sy, 0, 0, static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h)};
            d_.copy_regions(fi(target), fi(shown), &r, 1);
        }
        d_.sample(fi(shown));
    }
    void present_upload(R::GsImage* shown, const R::GsBuffer* src, std::uint64_t off) override {
        d_.upload_rect(fi(shown), {0, 0, shown->w, shown->h}, fb(src), off);
        d_.sample(fi(shown));
    }
    void read_image(R::GsImage* im, R::GsBuffer* dst) override { d_.read_image(fi(im), fb(dst), 0); }

private:
    void resume() {
        d_.begin_rendering(fi(target_), fi(depth_), nullptr, nullptr);
        d_.set_viewport(0, 0, static_cast<float>(target_->w), static_cast<float>(target_->h), 0, 1);
        rendering_ = true;
    }
    bool key(const R::GsDrawKey& k, const R::GsBuffer* vb, const std::uint32_t* pal, G::PipeKey& pk, G::Bindings& b) const {
        const std::uint32_t p = k.pipe;
        if ((p & (R::kGsPipeTie | R::kGsPipeMrp | R::kGsPipeMrpZ | R::kGsPipeSimple | R::kGsPipeInst)) != 0) return false;
        pk.vs = kVert;
        pk.fs = (p & R::kGsPipeFetch) != 0 ? kFetch : (p & R::kGsPipeDst) != 0 ? kDst : (p & R::kGsPipeEarlyZ) != 0 ? kEarly : kFrag;
        pk.blend = static_cast<std::uint8_t>(p & 1u);
        pk.blend_op = static_cast<std::uint8_t>((p >> 1) & 3u);
        pk.src = static_cast<std::uint8_t>((p >> 3) & 31u);
        pk.dst = static_cast<std::uint8_t>((p >> 8) & 31u);
        pk.src_a = 1;  // (VK_BLEND_FACTOR_ONE, ZERO, ADD: rac2's)
        pk.dst_a = 0;
        pk.alpha_op = 1;  // (VK_BLEND_OP_ADD + 1: the alpha's operation is rac2's add even when the colour's subtracts)
        pk.write_mask = static_cast<std::uint8_t>((p >> 13) & 15u);
        pk.depth_test = static_cast<std::uint8_t>(k.cmp + 1);
        pk.depth_write = static_cast<std::uint8_t>(k.dwrite != 0);
        pk.vertex_layout = 1;
        pk.reads_target = static_cast<std::uint8_t>(k.pad & 1u);
        b.vertices = fb(vb);
        const bool fetch = (p & R::kGsPipeFetch) != 0;
        b.frame = fetch ? nullptr : fi(k.tex);
        b.frame_sampler.linear = 1;  // (rac2's one sampler: linear, clamped; texelFetch ignores it)
        static_assert(sizeof(R::GsPush) <= G::kPushBytes);
        std::memcpy(b.push, &k.push, sizeof(R::GsPush));
        b.push_size = sizeof(R::GsPush);
        if ((k.pad >> 2) != 0 && pal != nullptr) {
            b.inline_data = pal;
            b.inline_size = R::kGsPalBytes;
        }
        b.blend_const = k.bconst;
        return true;
    }

    G::Device& d_;
    std::vector<G::ShaderBlob> blobs_;
    G::VertexLayout layout_;
    R::GsCaps caps_;
    R::GsImage* target_ = nullptr;
    R::GsImage* depth_ = nullptr;
    bool rendering_ = false;
};

}  // namespace

std::unique_ptr<R::GsDevice> make_device(G::Device& d, std::vector<G::ShaderBlob> blobs) {
    return std::make_unique<FacadeGsDevice>(d, std::move(blobs));
}

}  // namespace RAC_GS_GPU_DEVICE_NS::facade
