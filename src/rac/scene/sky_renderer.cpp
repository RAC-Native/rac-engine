// rac/scene/sky_renderer.cpp: see sky_renderer.h
#include <rac/scene/sky_renderer.h>

#include <rac/scene/view_push.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace rac::scene {

namespace {
struct Star {  // sky.vert's Sprite
    float x, y, z, size, turn;
    std::uint32_t rgba;
};
static_assert(sizeof(Star) == 24);
}  // namespace

struct SkyRenderer::Impl {
    struct Stars {
        std::uint32_t first, count;
        std::int32_t texture;
    };
    gpu::Device& dev;
    gpu::ShaderId first;
    gpu::Buffer *vertices = nullptr, *indices = nullptr;
    std::vector<SkyRange> ranges;
    std::vector<SkyMeshes::Shell> shells;
    std::vector<Texture> textures;
    bool flat = false;
    std::vector<gpu::Buffer*> sprites;  // by slot
    int now = 0;
    std::span<const SkyPart> parts;
    std::vector<Stars> stars;  // by texture: they only add, in any order

    Impl(gpu::Device& d, gpu::ShaderId f, int slots) : dev(d), first(f), sprites(static_cast<std::size_t>(slots)) {}
    void drop(gpu::Buffer*& b) {
        if (b != nullptr) dev.destroy(b);
        b = nullptr;
    }
    void texture(gpu::Bindings& b, std::int32_t i) const {
        const bool has = i >= 0 && static_cast<std::size_t>(i) < textures.size();
        b.texture = has ? textures[static_cast<std::size_t>(i)].image : nullptr;
        if (has) b.sampler = textures[static_cast<std::size_t>(i)].sampler;
    }
};

SkyRenderer::SkyRenderer(gpu::Device& device, gpu::ShaderId first, int slots) : p_(std::make_unique<Impl>(device, first, slots)) {}
SkyRenderer::~SkyRenderer() {
    p_->dev.wait_idle();
    p_->drop(p_->vertices), p_->drop(p_->indices);
    for (gpu::Buffer*& b : p_->sprites) p_->drop(b);
}

bool SkyRenderer::load(const SkyMeshes& m, std::string& error) {
    Impl& r = *p_;
    r.dev.wait_idle();
    r.drop(r.vertices), r.drop(r.indices);
    r.ranges.clear(), r.shells.clear(), r.parts = {}, r.stars.clear();
    r.textures.assign(m.textures.begin(), m.textures.end());
    r.flat = m.flat;
    if (m.vertices.empty() || m.indices.empty()) return true;  // (stars alone, or nothing)
    r.vertices = r.dev.make_buffer(gpu::BufferKind::Storage, m.vertices.size_bytes());
    r.indices = r.dev.make_buffer(gpu::BufferKind::Index, m.indices.size_bytes());
    if (r.vertices == nullptr || r.indices == nullptr) {
        r.drop(r.vertices), r.drop(r.indices);
        error = "no memory for the sky";
        return false;
    }
    std::memcpy(r.vertices->ptr, m.vertices.data(), m.vertices.size_bytes());
    std::memcpy(r.indices->ptr, m.indices.data(), m.indices.size_bytes());
    r.ranges.assign(m.ranges.begin(), m.ranges.end());
    r.shells.assign(m.shells.begin(), m.shells.end());
    return true;
}

bool SkyRenderer::begin_frame(int slot, const Sky& sky) {
    Impl& r = *p_;
    r.now = slot;
    r.parts = sky.parts;
    r.stars.clear();
    if (sky.sprites.empty()) return true;
    gpu::Buffer*& b = r.sprites[static_cast<std::size_t>(slot)];
    const std::uint64_t want = sky.sprites.size() * sizeof(Star);
    if (b == nullptr || b->size < want) {
        r.drop(b);
        b = r.dev.make_buffer(gpu::BufferKind::Storage, std::max<std::uint64_t>(want, 256 * sizeof(Star)));
        if (b == nullptr) return false;
    }
    Star* out = reinterpret_cast<Star*>(b->ptr);
    std::uint32_t at = 0;
    for (std::int32_t t = -1; t < static_cast<std::int32_t>(r.textures.size()); ++t) {
        const std::uint32_t from = at;
        for (const SkySprite& s : sky.sprites)
            if (s.texture == t) out[at++] = {s.to.x, s.to.y, s.to.z, s.size, s.turn, s.rgba};
        if (at != from) r.stars.push_back({from, at - from, t});
    }
    return true;
}

bool SkyRenderer::draw(const View& view) {
    Impl& r = *p_;
    struct Push {
        float clip[16];
        float plane[4];
    } push{};
    const ViewPush of_view = view_push(view);
    push.plane[0] = 1.0f / view.tan_x, push.plane[1] = (view.rows_up ? 1.0f : -1.0f) / view.tan_y, push.plane[2] = view.depth.reversed ? 0.0f : 1.0f, push.plane[3] = r.flat ? 1.0f : 0.0f;
    gpu::Bindings b;
    b.push_size = sizeof push;
    gpu::PipeKey key;
    key.depth_test = depth_test_of(view);
    key.blend = 1;
    bool ok = true;
    for (const SkyPart& part : r.parts) {
        const bool stars = part.shell < 0;
        const Vec3 axis[3] = {part.x, part.y, part.z};
        for (int c = 0; c < 3; ++c)
            for (int k = 0; k < 4; ++k) push.clip[4 * c + k] = of_view.clip[k] * axis[c].x + of_view.clip[4 + k] * axis[c].y + of_view.clip[8 + k] * axis[c].z;
        std::memcpy(b.push, &push, sizeof push);
        if (stars) {
            key.vs = r.first + kSkySpriteVert, key.fs = r.first + kSkySpriteFrag;
            key.src = 1, key.dst = 1, key.src_a = 0, key.dst_a = 1;  // (VkBlendFactor: one, one)
            b.buffers[0] = r.sprites[static_cast<std::size_t>(r.now)];
            for (const Impl::Stars& s : r.stars) {
                r.texture(b, s.texture);
                ok &= r.dev.draw(key, b, 6 * s.first, 6 * s.count);
            }
            continue;
        }
        if (static_cast<std::size_t>(part.shell) >= r.shells.size()) continue;
        key.vs = r.first + kSkyVert, key.fs = r.first + kSkyFrag;
        key.src = kSrcAlpha, key.dst = kOneMinusSrcAlpha, key.src_a = 0, key.dst_a = 1;
        b.buffers[0] = r.vertices;
        const SkyMeshes::Shell& s = r.shells[static_cast<std::size_t>(part.shell)];
        for (std::uint32_t i = s.first; i < s.first + s.count; ++i) {
            r.texture(b, r.ranges[i].texture);
            ok &= r.dev.draw_indexed(key, b, r.indices, r.ranges[i].first_index, r.ranges[i].index_count, 0);
        }
    }
    return ok;
}

}  // namespace rac::scene
