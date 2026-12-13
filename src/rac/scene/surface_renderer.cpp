// rac/scene/surface_renderer.cpp: see surface_renderer.h
#include <rac/scene/surface_renderer.h>

#include <rac/scene/view_push.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace rac::scene {

namespace {
enum : std::uint32_t { kTextured = 1, kTurns = 2, kTextureAlpha = 4, kSolid = 8, kAdds = 16 };
struct Push {  // surface.vert's and surface.frag's
    float clip[16];
    float fog_colour[3], opacity;
    float clear_least, clear_most, cut, turned;
    std::uint32_t flags, layer, next, rest;
};
static_assert(sizeof(Push) <= gpu::kPushBytes);
}  // namespace

struct SurfaceRenderer::Impl {
    struct Chunk {
        gpu::Buffer* buffer = nullptr;
        std::uint64_t used = 0;  // bytes
    };
    struct Kept {
        SurfaceBatch batch;
        std::uint32_t chunk;
    };
    gpu::Device& dev;
    gpu::ShaderId first;
    std::vector<EffectTexture> textures;
    std::vector<std::vector<Chunk>> chunks;  // by slot: what was drawn from is not moved
    int now = 0;
    std::vector<Kept> batches;

    Impl(gpu::Device& d, gpu::ShaderId f, int slots) : dev(d), first(f), chunks(static_cast<std::size_t>(slots)) {}
    const EffectTexture* texture(std::int32_t t) const {
        if (t < 0 || static_cast<std::size_t>(t) >= textures.size()) return nullptr;
        const EffectTexture& e = textures[static_cast<std::size_t>(t)];
        return e.in.image != nullptr ? &e : nullptr;
    }
};

SurfaceRenderer::SurfaceRenderer(gpu::Device& device, gpu::ShaderId first, int slots) : p_(std::make_unique<Impl>(device, first, slots)) {}
SurfaceRenderer::~SurfaceRenderer() {
    p_->dev.wait_idle();
    for (const auto& of_slot : p_->chunks)
        for (const Impl::Chunk& c : of_slot) p_->dev.destroy(c.buffer);
}

void SurfaceRenderer::textures(std::span<const EffectTexture> all) { p_->textures.assign(all.begin(), all.end()); }

void SurfaceRenderer::begin_frame(int slot) {
    Impl& r = *p_;
    r.now = slot;
    r.batches.clear();
    std::vector<Impl::Chunk>& of_slot = r.chunks[static_cast<std::size_t>(slot)];
    if (of_slot.size() > 1) {  // (one that holds what they all did)
        std::uint64_t all = 0;
        for (const Impl::Chunk& c : of_slot) all += c.buffer->size, r.dev.destroy(c.buffer);
        of_slot.clear();
        if (gpu::Buffer* b = r.dev.make_buffer(gpu::BufferKind::Storage, all)) of_slot.push_back({b, 0});
    }
    for (Impl::Chunk& c : of_slot) c.used = 0;
}

std::uint32_t SurfaceRenderer::add(std::span<const SurfaceVertex> vertices, std::span<const SurfaceBatch> batches) {
    Impl& r = *p_;
    const std::uint32_t number = static_cast<std::uint32_t>(r.batches.size());
    if (batches.empty()) return number;
    std::vector<Impl::Chunk>& of_slot = r.chunks[static_cast<std::size_t>(r.now)];
    const std::uint64_t want = vertices.size_bytes();
    if (of_slot.empty() || of_slot.back().buffer->size - of_slot.back().used < want) {
        gpu::Buffer* b = r.dev.make_buffer(gpu::BufferKind::Storage, std::max<std::uint64_t>(want + want / 2, 4096 * sizeof(SurfaceVertex)));
        if (b == nullptr) return ~0u;
        of_slot.push_back({b, 0});
    }
    Impl::Chunk& c = of_slot.back();
    if (want != 0) std::memcpy(static_cast<std::uint8_t*>(static_cast<void*>(c.buffer->ptr)) + c.used, vertices.data(), want);
    const std::uint32_t before = static_cast<std::uint32_t>(c.used / sizeof(SurfaceVertex));
    c.used += want;
    for (const SurfaceBatch& b : batches) {
        r.batches.push_back({b, static_cast<std::uint32_t>(of_slot.size() - 1)});
        r.batches.back().batch.first += before;
    }
    return number;
}

bool SurfaceRenderer::draw(const View& view, std::uint32_t first, std::uint32_t count) {
    Impl& r = *p_;
    Push push{};
    const ViewPush of_view = view_push(view);
    std::memcpy(push.clip, of_view.clip, sizeof push.clip);
    gpu::Bindings b;
    b.push_size = sizeof push;
    gpu::PipeKey key;
    key.vs = r.first + kSurfaceVert, key.fs = r.first + kSurfaceFrag;
    key.depth_test = depth_test_of(view);
    key.blend = 1, key.src = 1, key.dst = kOneMinusSrcAlpha, key.src_a = 0, key.dst_a = 1;  // (VkBlendFactor: one; what adds has no alpha)
    const std::size_t all = r.batches.size(), from = std::min<std::size_t>(first, all), to = from + std::min<std::size_t>(count, all - from);
    bool ok = true;
    for (std::size_t i = from; i < to; ++i) {
        const SurfaceBatch& s = r.batches[i].batch;
        if (s.count == 0) continue;
        const EffectTexture *t = r.texture(s.texture), *n = r.texture(s.next);
        const bool turns = t != nullptr && n != nullptr && n->in.image == t->in.image && s.turned > 0;
        push.fog_colour[0] = s.fog_colour.x, push.fog_colour[1] = s.fog_colour.y, push.fog_colour[2] = s.fog_colour.z;
        push.opacity = s.opacity, push.clear_least = s.clear_least, push.clear_most = s.clear_most, push.cut = s.cut, push.turned = s.turned;
        push.flags = (t != nullptr ? kTextured : 0u) | (turns ? kTurns : 0u) | (s.texture_alpha ? kTextureAlpha : 0u) | (s.mix == SurfaceBatch::Mix::Solid ? kSolid : 0u) |
                     (s.mix == SurfaceBatch::Mix::Adds || s.mix == SurfaceBatch::Mix::Takes ? kAdds : 0u);
        push.layer = t != nullptr ? t->layer : 0, push.next = turns ? n->layer : 0;
        std::memcpy(b.push, &push, sizeof push);
        b.buffers[0] = r.chunks[static_cast<std::size_t>(r.now)][r.batches[i].chunk].buffer;
        const Texture in = t != nullptr ? t->in : Texture{};
        b.texture = in.image, b.sampler = in.sampler;
        const bool takes = s.mix == SurfaceBatch::Mix::Takes;
        key.blend_op = takes ? 2 : 0, key.alpha_op = takes ? 1 : 0, key.dst = takes ? 1 : kOneMinusSrcAlpha;  // (VkBlendOp: what is behind less this; the alpha as ever)
        const bool apart = s.writes_depth && s.depth_cut > s.cut;  // (the colour, then the depth of fewer pixels)
        key.depth_write = s.writes_depth && !apart ? 1 : 0, key.write_mask = 0xf;
        ok &= r.dev.draw(key, b, s.first, s.count);
        if (!apart) continue;
        push.cut = s.depth_cut;
        std::memcpy(b.push, &push, sizeof push);
        key.depth_write = 1, key.write_mask = 0;
        ok &= r.dev.draw(key, b, s.first, s.count);
    }
    return ok;
}

}  // namespace rac::scene
