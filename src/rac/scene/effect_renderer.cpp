// rac/scene/effect_renderer.cpp: see effect_renderer.h
#include <rac/scene/effect_renderer.h>

#include <rac/scene/view_push.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace rac::scene {

namespace {
struct Quad {  // effect.vert's
    Vec3 at;
    std::uint32_t flags;
    Vec3 corner[4];
    std::uint32_t rgba[4];
    float uv[4][2];
    float fade[4];  // where it starts to be seen and one over how long that takes, where it ends to be and one over
    float nearest, ease, width;  // (ease: a ribbon's width at its end)
    std::uint32_t layer;
};
static_assert(sizeof(Quad) == 144);
enum : std::uint32_t { kFacing = 1, kLine = 2, kAdds = 4, kTextured = 8, kRibbon = 16, kFogged = 24 };  // (from bit 24: the fog's part of it, of 255)
float over(float length) { return length > 0 ? 1.0f / length : 1.0e30f; }
}  // namespace

struct EffectRenderer::Impl {
    struct Run {
        std::uint32_t first, count;
        std::int32_t texture;  // whose image it has; -1: none of its quads has one
    };
    gpu::Device& dev;
    gpu::ShaderId first;
    std::vector<EffectTexture> textures;
    std::vector<gpu::Buffer*> quads;  // by slot
    int now = 0;
    std::vector<Run> runs;

    Impl(gpu::Device& d, gpu::ShaderId f, int slots) : dev(d), first(f), quads(static_cast<std::size_t>(slots)) {}
    bool has(std::int32_t t) const { return t >= 0 && static_cast<std::size_t>(t) < textures.size() && textures[static_cast<std::size_t>(t)].in.image != nullptr; }
    bool same(std::int32_t a, std::int32_t b) const {
        const Texture &x = textures[static_cast<std::size_t>(a)].in, &y = textures[static_cast<std::size_t>(b)].in;
        return x.image == y.image && std::memcmp(&x.sampler, &y.sampler, sizeof x.sampler) == 0;
    }
};

EffectRenderer::EffectRenderer(gpu::Device& device, gpu::ShaderId first, int slots) : p_(std::make_unique<Impl>(device, first, slots)) {}
EffectRenderer::~EffectRenderer() {
    p_->dev.wait_idle();
    for (gpu::Buffer* b : p_->quads)
        if (b != nullptr) p_->dev.destroy(b);
}

void EffectRenderer::textures(std::span<const EffectTexture> all) {
    p_->textures.assign(all.begin(), all.end());
    p_->runs.clear();
}

bool EffectRenderer::begin_frame(int slot, std::span<const EffectQuad> quads) {
    Impl& r = *p_;
    r.now = slot;
    r.runs.clear();
    if (quads.empty()) return true;
    gpu::Buffer*& b = r.quads[static_cast<std::size_t>(slot)];
    const std::uint64_t want = quads.size() * sizeof(Quad);
    if (b == nullptr || b->size < want) {
        if (b != nullptr) r.dev.destroy(b);
        b = r.dev.make_buffer(gpu::BufferKind::Storage, std::max<std::uint64_t>(want + want / 2, 512 * sizeof(Quad)));
        if (b == nullptr) return false;
    }
    std::uint32_t first;
    return append(quads, first);
}

bool EffectRenderer::append(std::span<const EffectQuad> quads, std::uint32_t& first) {
    Impl& r = *p_;
    if (quads.empty()) return false;
    gpu::Buffer* b = r.quads[static_cast<std::size_t>(r.now)];
    first = r.runs.empty() ? 0 : r.runs.back().first + r.runs.back().count;
    // Never grow or overwrite storage already referenced by commands in this slot.
    if (!b || first + quads.size() > b->size / sizeof(Quad)) return false;
    Quad* out = reinterpret_cast<Quad*>(b->ptr) + first;
    for (const EffectQuad& q : quads) {
        const bool textured = r.has(q.texture);
        Quad g;
        g.at = q.at;
        using Shape = EffectQuad::Shape;
        g.flags = (q.shape == Shape::Facing ? kFacing : q.shape == Shape::Line ? kLine : q.shape == Shape::Ribbon ? kRibbon : 0u) | (q.adds ? kAdds : 0u) | (textured ? kTextured : 0u) |
                  static_cast<std::uint32_t>(std::lround((1.0f - std::clamp(q.clear, 0.0f, 1.0f)) * 255.0f)) << kFogged;
        std::memcpy(g.corner, q.corner, sizeof g.corner);
        std::memcpy(g.rgba, q.rgba, sizeof g.rgba);
        std::memcpy(g.uv, q.uv, sizeof g.uv);
        g.fade[0] = q.fade_near, g.fade[1] = over(q.fade_in), g.fade[2] = q.fade_far, g.fade[3] = over(q.fade_out);
        g.nearest = q.nearest, g.ease = q.shape == Shape::Ribbon ? q.width_end : q.ease, g.width = q.width;
        g.layer = textured ? r.textures[static_cast<std::size_t>(q.texture)].layer : 0;
        std::memcpy(out++, &g, sizeof g);
        if (r.runs.empty() || (textured && r.runs.back().texture >= 0 && !r.same(q.texture, r.runs.back().texture)))
            r.runs.push_back({first + static_cast<std::uint32_t>(&q - quads.data()), 0, -1});
        if (textured) r.runs.back().texture = q.texture;
        ++r.runs.back().count;
    }
    return true;
}

bool EffectRenderer::draw(const View& view, std::uint32_t first, std::uint32_t count) {
    Impl& r = *p_;
    struct Push {
        float clip[16];
        float plane[4];
        float eye[4];
        float fog[4];
    } push{};
    const ViewPush of_view = view_push(view);
    std::memcpy(push.clip, of_view.clip, sizeof push.clip);
    push.plane[0] = 1.0f / view.tan_x, push.plane[1] = (view.rows_up ? 1.0f : -1.0f) / view.tan_y, push.plane[2] = view.near_z;
    push.eye[0] = view.eye.x, push.eye[1] = view.eye.y, push.eye[2] = view.eye.z;
    push.fog[0] = view.fog_colour.x, push.fog[1] = view.fog_colour.y, push.fog[2] = view.fog_colour.z;
    gpu::Bindings b;
    b.push_size = sizeof push;
    std::memcpy(b.push, &push, sizeof push);
    b.buffers[0] = r.quads[static_cast<std::size_t>(r.now)];
    gpu::PipeKey key;
    key.vs = r.first + kEffectVert, key.fs = r.first + kEffectFrag;
    key.depth_test = depth_test_of(view);
    key.blend = 1, key.src = 1, key.dst = kOneMinusSrcAlpha, key.src_a = 0, key.dst_a = 1;  // (VkBlendFactor: one; what adds has no alpha)
    const std::uint32_t end = count > ~0u - first ? ~0u : first + count;
    bool ok = true;
    for (const Impl::Run& run : r.runs) {
        const std::uint32_t from = std::max(run.first, first), to = std::min(run.first + run.count, end);
        if (from >= to) continue;
        const Texture none;
        const Texture& t = run.texture >= 0 ? r.textures[static_cast<std::size_t>(run.texture)].in : none;
        b.texture = t.image, b.sampler = t.sampler;
        ok &= r.dev.draw(key, b, 6 * from, 6 * (to - from));
    }
    return ok;
}

}  // namespace rac::scene
