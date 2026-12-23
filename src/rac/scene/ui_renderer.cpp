// rac/scene/ui_renderer.cpp: see ui_renderer.h
#include <rac/scene/ui_renderer.h>

#include <rac/scene/frame_data.h>
#include <rac/scene/view_push.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

namespace rac::scene {

namespace {
enum : std::uint32_t { kTextureColour = 1, kTextureAlpha = 2, kVertexColour = 4, kSolid = 8, kAdds = 16 };
struct Push {  // ui.vert's and ui.frag's
    float place[4];  // the sheet to clip space: x * [0] + [1], y * [2] + [3]
    float cut;
    std::uint32_t flags, layer;
    float opacity;
};
}  // namespace

UiPlace ui_place(const UiDrawList& list, UiBatch::Side side, float w, float h) {
    const float wide = w / (h * list.shape);  // the view's width in sheets
    const float sw = wide >= 1 ? w / wide : w, sh = wide >= 1 ? h : h * wide;
    UiPlace p{{sw / list.width, (w - sw) / 2}, {sh / list.height, (h - sh) / 2}};
    using Side = UiBatch::Side;
    if (side == Side::Fill) p.x[0] = w / list.width, p.x[1] = 0;
    // (whole pixels: text stays as sharp as in the middle)
    const float aside = std::round((w - sw) / 2 * std::clamp(list.spread, 0.0f, 1.0f));
    if (side == Side::Left) p.x[1] -= aside;
    if (side == Side::Right) p.x[1] += aside;
    if (list.rows_up) p.y[0] = -p.y[0], p.y[1] = h - p.y[1];
    return p;
}

struct UiRenderer::Impl {
    gpu::Device& dev;
    gpu::ShaderId first;
    std::vector<EffectTexture> textures;
    FrameData data;
    Impl(gpu::Device& d, gpu::ShaderId f, int slots) : dev(d), first(f), data(d, slots) {}
};

UiRenderer::UiRenderer(gpu::Device& device, gpu::ShaderId first, int slots) : p_(std::make_unique<Impl>(device, first, slots)) {}
UiRenderer::~UiRenderer() { p_->dev.wait_idle(); }
void UiRenderer::textures(std::span<const EffectTexture> all) { p_->textures.assign(all.begin(), all.end()); }
void UiRenderer::begin_frame(int slot) { p_->data.begin(slot); }

bool UiRenderer::draw(const gpu::Rect& area, const UiDrawList& list) {
    Impl& r = *p_;
    if (list.batches.empty() || area.w == 0 || area.h == 0) return true;
    const FrameData::Place at = r.data.add(list.vertices);
    if (at.buffer == nullptr) return false;
    const float w = static_cast<float>(area.w), h = static_cast<float>(area.h);
    r.dev.set_viewport(static_cast<float>(area.x), static_cast<float>(area.y), w, h, 0, 1);
    gpu::Bindings b;
    b.buffers[0] = at.buffer;
    b.push_size = sizeof(Push);
    gpu::PipeKey key;
    key.vs = r.first + kUiVert, key.fs = r.first + kUiFrag;
    key.blend = 1, key.src = 1, key.src_a = 0, key.dst_a = 1;  // (VkBlendFactor: one; what adds has no alpha)
    bool ok = true;
    for (const UiBatch& s : list.batches) {
        if (s.count == 0) continue;
        const UiPlace p = ui_place(list, s.side, w, h);
        // (a pixel is in where its middle is)
        const auto edge = [](float v, float most) { return static_cast<std::int32_t>(std::ceil(std::clamp(v, 0.0f, most) - 0.5f)); };
        const std::int32_t x0 = edge(s.clip[0] * p.x[0] + p.x[1], w), x1 = edge(s.clip[2] * p.x[0] + p.x[1], w);
        std::int32_t y0 = edge(s.clip[1] * p.y[0] + p.y[1], h), y1 = edge(s.clip[3] * p.y[0] + p.y[1], h);
        if (list.rows_up) std::swap(y0, y1);
        if (x1 <= x0 || y1 <= y0) continue;
        r.dev.set_scissor({area.x + x0, area.y + y0, static_cast<std::uint32_t>(x1 - x0), static_cast<std::uint32_t>(y1 - y0)});
        const EffectTexture* t = s.texture >= 0 && static_cast<std::size_t>(s.texture) < r.textures.size() ? &r.textures[static_cast<std::size_t>(s.texture)] : nullptr;
        if (t != nullptr && t->in.image == nullptr) t = nullptr;
        using Mix = UiBatch::Mix;
        Push push{};
        push.place[0] = 2 * p.x[0] / w, push.place[1] = 2 * p.x[1] / w - 1, push.place[2] = 2 * p.y[0] / h, push.place[3] = 2 * p.y[1] / h - 1;
        push.opacity = s.opacity;
        push.flags = (t != nullptr && s.texture_colour ? kTextureColour : 0u) | (t != nullptr && s.texture_alpha ? kTextureAlpha : 0u) |
                     (s.vertex_colour || t == nullptr || !s.texture_colour ? kVertexColour : 0u) | (s.mix == Mix::Solid ? kSolid : 0u) | (s.mix == Mix::Adds || s.mix == Mix::Takes ? kAdds : 0u);
        push.layer = t != nullptr ? t->layer : 0;
        const Texture in = t != nullptr ? t->in : Texture{};
        b.texture = in.image, b.sampler = in.sampler;
        const bool takes = s.mix == Mix::Takes;
        // (VkCompareOp + 1: less 1, less or equal 3, greater 4, greater or equal 6, always 7)
        const int nearer = s.nearer_alone ? (list.reversed_depth ? 4 : 1) : list.reversed_depth ? 6 : 3;
        key.depth_test = static_cast<std::uint8_t>(s.tests_depth ? nearer + 1 : s.writes_depth ? 7 + 1 : 0);
        key.blend_op = takes ? 2 : 0, key.alpha_op = takes ? 1 : 0, key.dst = takes ? 1 : kOneMinusSrcAlpha;  // (VkBlendOp: what is behind less this; the alpha as ever)
        const auto pass = [&](float cut, bool colour, bool depth) {
            push.cut = cut;
            std::memcpy(b.push, &push, sizeof push);
            key.write_mask = colour ? 0xf : 0, key.depth_write = depth ? 1 : 0;
            ok &= r.dev.draw(key, b, at.first + s.first, s.count);
        };
        if (s.writes_depth && s.depth_cut > s.cut) {  // (the depth of fewer pixels, then the colour of those it did not hide)
            pass(s.depth_cut, false, true);
            if (s.tests_depth) key.depth_test = static_cast<std::uint8_t>((list.reversed_depth ? 6 : 3) + 1);
            pass(s.cut, true, false);
        } else {
            pass(s.cut, true, s.writes_depth);
        }
    }
    r.dev.set_scissor(area);
    return ok;
}

}  // namespace rac::scene
