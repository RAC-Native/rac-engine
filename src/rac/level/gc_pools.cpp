// rac/level/gc_pools.cpp: see gc_pools.h
#include <rac/level/gc_pools.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace rac::level {

using scene::SurfaceBatch;
using scene::SurfaceVertex;
using scene::Vec3;

namespace {

template <class T>
T get(std::span<const std::uint8_t> memory, std::size_t at) {
    T v{};
    if (at + sizeof v <= memory.size()) std::memcpy(&v, &memory[at], sizeof v);
    return v;
}

constexpr std::uint32_t kFirstTexture = 100;  // (the pools' numbers count from here in the effects' textures)
constexpr std::uint32_t kUnder = 22;          // the effects' texture under every pool's colour: its corner's colour alone
constexpr std::uint32_t kMost = 64;           // points: what the original has room for

std::uint32_t faded(std::uint32_t rgba, float way) {
    return (rgba & 0xffffff) | static_cast<std::uint32_t>(static_cast<float>(rgba >> 24) * std::clamp(way, 0.0f, 1.0f)) << 24;
}

// What a texture that repeats is at 0, 0: the four pixels around it. 255 = 1
void corner(const ParticleTextures& textures, std::uint32_t number, float out[4]) {
    std::fill_n(out, 4, 255.0f);
    if (number >= textures.all.size()) return;
    const ParticleTextures::Image& i = textures.all[number];
    if (i.px.empty()) return;
    const std::uint32_t p[4] = {i.px[0], i.px[i.w - 1], i.px[std::size_t{i.w} * (i.h - 1)], i.px[std::size_t{i.w} * i.h - 1]};
    for (int c = 0; c < 4; ++c) {
        out[c] = 0;
        for (const std::uint32_t q : p) out[c] += 0.25f * static_cast<float>(q >> 8 * c & 255);
    }
}

}  // namespace

bool read_pool(std::span<const std::uint8_t> memory, const PoolTables& t, const ParticleTextures& textures, const scene::View& view, std::uint32_t moby,
               std::vector<SurfaceVertex>& vertices, std::vector<SurfaceBatch>& batches) {
    const auto u = [&](std::size_t at) { return get<std::uint32_t>(memory, at); };
    const auto i = [&](std::size_t at) { return get<std::int32_t>(memory, at); };
    const auto f = [&](std::size_t at) { return get<float>(memory, at); };
    const std::uint32_t data = u(moby + 0x68), shape = u(t.shapes + std::size_t{4} * u(data + 0x3c)), points = u(shape);
    if (data == 0 || shape == 0 || points < 3 || points > kMost || std::size_t{shape} + 0x10 + std::size_t{16} * points > memory.size()) return false;

    const bool one = u(data + 0x10) != 0;  // the pictures are one texture, two by two; else each the next texture, added
    const std::int32_t pictures = std::clamp(i(data + 0x14), 0, 4), first = i(data + 0x18);
    const std::uint32_t fades = u(data + 0x5c);  // points from either end of the strip to where it is all there, two by two
    const std::uint32_t colour = u(data), light = u(data + 8);

    const bool fog = (t.hero_state != 0 && u(t.hero_state) == t.fog_state) || (t.fog != 0 && get<std::uint8_t>(memory, t.fog) != 0);
    const float near_clear = fog ? view.fog_near_clear : 1.0f, far_clear = fog ? view.fog_far_clear : 249.9f / 255;

    float lift = 0;
    if (const std::int32_t wave = i(data + 0x90); wave != 0) lift = static_cast<float>(wave / 2) * (1 + std::sin(f(data + 0x94)));

    // it may turn one way and back, about its moby or a place of its own
    const float middle_x = f(data + 0x80), middle_y = f(data + 0x84), period = f(data + 0x40);
    const bool turns = static_cast<std::int32_t>(period) != 0;
    float cos = 1, sin = 0, about_x = 0, about_y = 0;
    const float stretch_x = f(data + 0x48), stretch_y = f(data + 0x4c);
    if (turns) {
        const float pi = std::numbers::pi_v<float>;
        const float angle = (static_cast<float>(i(t.clock) % static_cast<std::int32_t>(period)) / period * 2 * pi - pi) * f(data + 0x50);
        cos = std::cos(angle), sin = std::sin(angle);
        const std::uint32_t from = u(data + 0x44) != 0 ? moby + 0x10 : data + 0x80;
        about_x = f(from), about_y = f(from + 4);
    }

    float under[4];
    corner(textures, textures.effects + kUnder, under);
    std::uint32_t tinted = 0;
    for (int c = 0; c < 4; ++c) tinted |= static_cast<std::uint32_t>(std::min(static_cast<float>(colour >> 8 * c & 255) * under[c] / 255, 255.0f)) << 8 * c;

    std::vector<SurfaceVertex> strip(points);
    for (std::uint32_t p = 0; p < points; ++p) {
        const std::size_t from = shape + 0x10 + std::size_t{16} * p;
        SurfaceVertex& v = strip[p];
        v.at = {f(from), f(from + 4), f(from + 8) + lift};
        v.uv[0] = v.at.x, v.uv[1] = v.at.y;
        if (turns) {
            const float x = (v.at.x - about_x) * stretch_x, y = (v.at.y - about_y) * stretch_y;
            v.uv[0] = x * cos + y * sin + about_x, v.uv[1] = y * cos - x * sin + about_y;
        }
        v.uv[0] -= middle_x, v.uv[1] -= middle_y;
        float way = 1;
        if (fades != 0 && p <= 2 * fades)
            way = static_cast<float>(p / 2) / static_cast<float>(fades);
        else if (fades != 0 && p + 2 * fades >= points)
            way = static_cast<float>((points - p - 1) / 2) / static_cast<float>(fades);
        v.rgba = faded(tinted, way), v.layers = faded(light, way);
        const float z = (v.at.x - view.eye.x) * view.forward.x + (v.at.y - view.eye.y) * view.forward.y + (v.at.z - view.eye.z) * view.forward.z;
        const float far = view.fog_far > view.fog_near ? std::clamp((z - view.fog_near) / (view.fog_far - view.fog_near), 0.0f, 1.0f) : 0.0f;
        v.clear = near_clear + (far_clear - near_clear) * far;
    }

    SurfaceBatch b;
    const auto add = [&] {
        b.first = static_cast<std::uint32_t>(vertices.size());
        for (std::uint32_t p = 0; p + 2 < points; ++p)
            for (std::uint32_t k = 0; k < 3; ++k) vertices.push_back(strip[p + k]);
        b.count = static_cast<std::uint32_t>(vertices.size()) - b.first;
        batches.push_back(b);
    };
    const bool whole = (colour >> 24 & 0x80) != 0 && fades == 0;
    b.fog_colour = view.fog_colour;
    b.mix = whole && tinted >> 24 >= 0x80 ? SurfaceBatch::Mix::Solid : SurfaceBatch::Mix::Covers;
    b.writes_depth = whole && tinted >> 24 >= 0x10;
    const std::uint32_t sizes = t.sizes + (one && pictures >= 3 ? 16 : 0);
    float unit = 2.5f * f(t.scale);
    if (!(unit > 0)) unit = 1;
    const auto size = [&](std::int32_t k) { return f(sizes + std::size_t{4} * static_cast<std::uint32_t>(k)) / unit; };
    const auto at = [&](std::int32_t k, int c) { return f(data + 0x60 + std::size_t{8} * static_cast<std::uint32_t>(k) + std::size_t{4} * static_cast<std::uint32_t>(c)); };
    const std::int32_t texture = static_cast<std::int32_t>(textures.effects + kFirstTexture) + first;
    if (one && pictures >= 2) {
        b.texture = texture;
        b.layers.pairs = static_cast<std::uint32_t>(pictures / 2);  // (the odd one at the end is not drawn)
        b.layers.takes = u(data + 0x34) != 0;
        for (std::int32_t k = 0; k < pictures / 2 * 2; ++k) b.layers.scale[k] = size(k), b.layers.at[k][0] = at(k, 0), b.layers.at[k][1] = at(k, 1);
    }
    add();
    if (one) return true;
    const std::vector<SurfaceVertex> flat = strip;
    b.mix = SurfaceBatch::Mix::Adds, b.writes_depth = false;
    for (std::int32_t k = 0; k < pictures; ++k) {
        for (std::uint32_t p = 0; p < points; ++p) {
            strip[p].uv[0] = flat[p].uv[0] * size(k) + at(k, 0), strip[p].uv[1] = flat[p].uv[1] * size(k) + at(k, 1);
            strip[p].rgba = flat[p].layers;
        }
        b.texture = texture + k;
        add();
    }
    return true;
}

void find_pools(std::span<const std::uint8_t> memory, const PoolTables& t, const ParticleTextures& textures, const scene::View& view, std::vector<SurfaceVertex>& vertices,
                std::vector<SurfaceBatch>& batches) {
    const std::uint32_t lists[2][3] = {{t.draw_count, t.draws, t.draw_mobys}, {t.later_count, t.later, t.later_mobys}};
    for (const auto& [counted, draws, mobys] : lists) {
        const std::uint32_t count = counted != 0 && t.function != 0 ? get<std::uint32_t>(memory, counted) : 0;
        for (std::uint32_t i = 0; i < count && count <= 64; ++i)
            if (get<std::uint32_t>(memory, draws + 4 * i) == t.function) read_pool(memory, t, textures, view, get<std::uint32_t>(memory, mobys + 4 * i), vertices, batches);
    }
}

}  // namespace rac::level
