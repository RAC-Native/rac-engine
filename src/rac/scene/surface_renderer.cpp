// rac/scene/surface_renderer.cpp: see surface_renderer.h
#include <rac/scene/surface_renderer.h>

#include <rac/scene/frame_data.h>
#include <rac/scene/view_push.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace rac::scene {

namespace {
enum : std::uint32_t { kTextured = 1, kTurns = 2, kTextureAlpha = 4, kSolid = 8, kAdds = 16, kFour = 32, kTake = 64 };
struct Push {  // surface.vert's and surface.frag's
    float clip[16];
    float fog_colour[3], opacity;
    float clear_least, clear_most, cut, turned;
    std::uint32_t flags, layer, next, rest;
};
static_assert(sizeof(Push) <= gpu::kPushBytes);
}  // namespace

struct SurfaceRenderer::Impl {
    struct Kept {
        SurfaceBatch batch;
        const gpu::Buffer* vertices;
        FrameData::Place layers = {};  // four vec4 of them
    };
    gpu::Device& dev;
    gpu::ShaderId first;
    std::vector<EffectTexture> textures;
    FrameData data;
    std::vector<Kept> batches;

    Impl(gpu::Device& d, gpu::ShaderId f, int slots) : dev(d), first(f), data(d, slots) {}
    const EffectTexture* texture(std::int32_t t) const {
        if (t < 0 || static_cast<std::size_t>(t) >= textures.size()) return nullptr;
        const EffectTexture& e = textures[static_cast<std::size_t>(t)];
        return e.in.image != nullptr ? &e : nullptr;
    }
};

SurfaceRenderer::SurfaceRenderer(gpu::Device& device, gpu::ShaderId first, int slots) : p_(std::make_unique<Impl>(device, first, slots)) {}
SurfaceRenderer::~SurfaceRenderer() { p_->dev.wait_idle(); }

void SurfaceRenderer::textures(std::span<const EffectTexture> all) { p_->textures.assign(all.begin(), all.end()); }

void SurfaceRenderer::begin_frame(int slot) {
    p_->data.begin(slot);
    p_->batches.clear();
}

std::uint32_t SurfaceRenderer::add(std::span<const SurfaceVertex> vertices, std::span<const SurfaceBatch> batches) {
    Impl& r = *p_;
    const std::uint32_t number = static_cast<std::uint32_t>(r.batches.size());
    if (batches.empty()) return number;
    const FrameData::Place at = r.data.add(vertices);
    if (at.buffer == nullptr) return ~0u;
    for (const SurfaceBatch& b : batches) {
        Impl::Kept kept{b, at.buffer};
        kept.batch.first += at.first;
        if (b.layers.pairs != 0) {
            std::array<float, 4> all[4];
            for (int l = 0; l < 4; ++l) all[l] = {b.layers.at[l][0], b.layers.at[l][1], b.layers.scale[l], 0};
            kept.layers = r.data.add(std::span<const std::array<float, 4>>(all));
            if (kept.layers.buffer == nullptr) return r.batches.resize(number), ~0u;
        }
        r.batches.push_back(kept);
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
        b.buffers[0] = r.batches[i].vertices;
        const Texture in = t != nullptr ? t->in : Texture{};
        b.texture = in.image, b.sampler = in.sampler;
        const bool takes = s.mix == SurfaceBatch::Mix::Takes;
        key.blend_op = takes ? 2 : 0, key.alpha_op = takes ? 1 : 0, key.dst = takes ? 1 : kOneMinusSrcAlpha;  // (VkBlendOp: what is behind less this; the alpha as ever)
        const bool layered = s.layers.pairs != 0 && t != nullptr && !takes;
        key.vs = r.first + (layered ? kSurfaceLayersVert : kSurfaceVert), key.fs = r.first + (layered ? kSurfaceLayersFrag : kSurfaceFrag);
        b.buffers[1] = layered ? r.batches[i].layers.buffer : nullptr;
        if (layered) {
            push.flags = (s.mix == SurfaceBatch::Mix::Solid ? kSolid : 0u) | (s.layers.pairs > 1 ? kFour : 0u) | (s.layers.takes ? kTake : 0u);
            push.next = r.batches[i].layers.first;
            std::memcpy(b.push, &push, sizeof push);
        }
        const bool apart = !layered && s.writes_depth && s.depth_cut > s.cut;  // (the colour, then the depth of fewer pixels)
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
