// rac/scene/shadow_renderer.cpp: see shadow_renderer.h
#include <rac/scene/shadow_renderer.h>

#include <rac/scene/view_push.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace rac::scene {

struct ShadowRenderer::Impl {
    gpu::Device& dev;
    gpu::ShaderId first;
    std::vector<gpu::Buffer*> points;  // by slot
    int now = 0;
    std::uint32_t front = 0, back = 0;  // vertices: the front faces', then the back ones'
    Vec3 colour;
    float strength = 0;
};

ShadowRenderer::ShadowRenderer(gpu::Device& device, gpu::ShaderId first, int slots)
    : p_(std::make_unique<Impl>(Impl{device, first, std::vector<gpu::Buffer*>(static_cast<std::size_t>(slots)), 0, 0, 0, {}, 0})) {}
ShadowRenderer::~ShadowRenderer() {
    p_->dev.wait_idle();
    for (gpu::Buffer* b : p_->points)
        if (b != nullptr) p_->dev.destroy(b);
}

bool ShadowRenderer::begin_frame(int slot, const Shadows& shadows) {
    Impl& r = *p_;
    r.now = slot;
    r.front = r.back = 0;
    r.colour = shadows.colour, r.strength = shadows.strength;
    const std::size_t front = shadows.front.size_bytes(), back = shadows.back.size_bytes();
    if (front + back == 0) return true;
    static_assert(sizeof(Vec3) == 12);  // (shadow.vert's three floats)
    gpu::Buffer*& b = r.points[static_cast<std::size_t>(slot)];
    if (b == nullptr || b->size < front + back) {
        const std::size_t want = std::max<std::size_t>(front + back, b != nullptr ? 2 * b->size : 64u << 10);
        if (b != nullptr) r.dev.destroy(b);
        b = r.dev.make_buffer(gpu::BufferKind::Storage, want);
        if (b == nullptr) return false;
    }
    if (front != 0) std::memcpy(b->ptr, shadows.front.data(), front);
    if (back != 0) std::memcpy(b->ptr + front, shadows.back.data(), back);
    r.front = static_cast<std::uint32_t>(shadows.front.size());
    r.back = static_cast<std::uint32_t>(shadows.back.size());
    return true;
}

bool ShadowRenderer::draw(const View& view, const gpu::Rect& area) {
    Impl& r = *p_;
    if (!r.dev.caps().stencil) return false;
    if (r.front == 0 || r.strength <= 0.0f) return true;
    struct Push {
        float clip[16];
        float colour[4];
    } push;
    const ViewPush of_view = view_push(view);
    std::memcpy(push.clip, of_view.clip, sizeof push.clip);
    push.colour[0] = r.colour.x, push.colour[1] = r.colour.y, push.colour[2] = r.colour.z, push.colour[3] = r.strength;
    gpu::Bindings b;
    b.buffers[0] = r.points[static_cast<std::size_t>(r.now)];
    b.push_size = sizeof push;
    std::memcpy(b.push, &push, sizeof push);

    r.dev.clear_stencil(area);
    gpu::PipeKey key;
    key.vs = r.first + kShadowVert, key.fs = r.first + kShadowFrag;
    key.write_mask = 0;
    key.depth_test = depth_test_of(view);
    key.stencil = gpu::kStencilUp;
    bool ok = r.dev.draw(key, b, 0, r.front);
    key.stencil = gpu::kStencilDown;
    if (r.back != 0) ok &= r.dev.draw(key, b, r.front, r.back);
    if (!ok) return false;
    key.vs = r.first + kShadowCoverVert;
    key.write_mask = 7;  // (the colour alone)
    key.depth_test = 0;
    key.stencil = gpu::kStencilInside;
    key.blend = 1, key.src = kSrcAlpha, key.dst = kOneMinusSrcAlpha, key.src_a = 0, key.dst_a = 1;
    return r.dev.draw(key, b, 0, 3);
}

}  // namespace rac::scene
