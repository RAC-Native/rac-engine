#include <rac/level/gc_quads.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rac::level {

using scene::EffectQuad;
using scene::Vec3;

namespace {

template <class T>
T get(std::span<const std::uint8_t> memory, std::size_t at) {
    T v{};
    if (at + sizeof v <= memory.size()) std::memcpy(&v, &memory[at], sizeof v);
    return v;
}
Vec3 three(std::span<const std::uint8_t> m, std::size_t at) { return {get<float>(m, at), get<float>(m, at + 4), get<float>(m, at + 8)}; }

// its corners in the world -> from its middle, and what the fog leaves there (the original's goes by corner)
void settle(EffectQuad& q, const scene::View& view) {
    q.at = {};
    for (const Vec3& c : q.corner) q.at.x += 0.25f * c.x, q.at.y += 0.25f * c.y, q.at.z += 0.25f * c.z;
    for (Vec3& c : q.corner) c = {c.x - q.at.x, c.y - q.at.y, c.z - q.at.z};
    const float z = (q.at.x - view.eye.x) * view.forward.x + (q.at.y - view.eye.y) * view.forward.y + (q.at.z - view.eye.z) * view.forward.z;
    const float way = view.fog_far > view.fog_near ? std::clamp((z - view.fog_near) / (view.fog_far - view.fog_near), 0.0f, 1.0f) : 0.0f;
    q.clear = view.fog_near_clear + (view.fog_far_clear - view.fog_near_clear) * way;
}

}  // namespace

void read_shadows(std::span<const std::uint8_t> memory, const QuadTables& t, const scene::View& view, std::vector<EffectQuad>& out) {
    const std::uint32_t count = t.shadow_count != 0 && t.shadows != 0 ? get<std::uint32_t>(memory, t.shadow_count) : 0;
    if (count > 32) return;
    constexpr float kCorner[4][4] = {{1, -1, 0, 1}, {-1, -1, 0, 0}, {1, 1, 1, 1}, {-1, 1, 1, 0}};  // x, y; u, v
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t p = t.shadows + std::size_t{32} * i;
        const Vec3 at = three(memory, p);
        Vec3 n = three(memory, p + 16);
        const float wide = get<float>(memory, p + 12), length = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        if (!(length > 0)) continue;
        n = {n.x / length, n.y / length, n.z / length};
        EffectQuad q;
        for (int k = 0; k < 4; ++k) {  // a flat square, pressed along the normal onto the ground
            const float x = kCorner[k][0], y = kCorner[k][1], up = x * n.x + y * n.y;
            q.corner[k] = {at.x + (x - n.x * up) * wide, at.y + (y - n.y * up) * wide, at.z - n.z * up * wide};
            q.uv[k][0] = kCorner[k][2], q.uv[k][1] = kCorner[k][3];
            q.rgba[k] = 0x40808080u;
        }
        q.texture = static_cast<std::int32_t>(t.first_texture);  // the effects' first
        settle(q, view);
        out.push_back(q);
    }
}

bool read_quad(std::span<const std::uint8_t> memory, const QuadTables& t, std::uint32_t record, std::uint32_t place, const scene::View& view, EffectQuad& out) {
    if (std::size_t{record} + 0x90 > memory.size() || std::size_t{place} + 0x40 > memory.size()) return false;
    const std::uint64_t name = get<std::uint64_t>(memory, record + 0x78), mix = get<std::uint64_t>(memory, record + 0x88) & 0xff;
    if (mix != 0x44 && mix != 0x48) return false;
    out = {};
    for (std::uint32_t i = 0; name != 0 && out.texture < 0 && i < t.texture_count; ++i)
        if (get<std::uint64_t>(memory, t.textures + std::size_t{16} * i) == name) out.texture = static_cast<std::int32_t>(t.first_texture + i);
    if (out.texture < 0) return false;
    out.adds = mix == 0x48;
    Vec3 row[4];
    for (std::uint32_t k = 0; k < 4 && place != 0; ++k) row[k] = three(memory, place + 16 * k);
    for (std::uint32_t k = 0; k < 4; ++k) {
        const Vec3 c = three(memory, record + 16 * k);
        out.corner[k] = place == 0 ? c
                                   : Vec3{c.x * row[0].x + c.y * row[1].x + c.z * row[2].x + row[3].x, c.x * row[0].y + c.y * row[1].y + c.z * row[2].y + row[3].y,
                                          c.x * row[0].z + c.y * row[1].z + c.z * row[2].z + row[3].z};
        out.rgba[k] = get<std::uint32_t>(memory, record + 0x40 + 4 * k);
        out.uv[k][0] = get<float>(memory, record + 0x50 + 8 * k), out.uv[k][1] = get<float>(memory, record + 0x54 + 8 * k);
    }
    settle(out, view);
    return true;
}

}  // namespace rac::level
