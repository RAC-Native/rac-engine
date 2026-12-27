// rac/scene/world_still.cpp: see world_still.h.
#include <rac/scene/world_still.h>

#include <algorithm>

namespace rac::scene {
namespace {

// `v` in `by`ths as 16 bits with a sign
bool half(float v, float by, std::uint32_t& out) {
    const float x = v * by;
    if (!(x >= -32768.0f && x <= 32767.0f)) return false;
    const auto i = static_cast<std::int32_t>(x);
    out = static_cast<std::uint32_t>(i) & 0xffffu;
    return static_cast<float>(i) == x;
}
std::uint32_t hash(const StillVertex& v) {
    std::uint32_t h = v.xy * 0x9e3779b1u ^ v.z_layer;
    h = (h ^ h >> 15) * 0x85ebca77u ^ v.uv;
    h = (h ^ h >> 13) * 0xc2b2ae3du ^ v.colour;
    return (h ^ h >> 16) * 0x27d4eb2fu;
}

}  // namespace

bool still_vertex(const Vertex& v, StillVertex& out) {
    std::uint32_t x = 0, y = 0, z = 0, s = 0, t = 0;
    const std::uint32_t colour = (v.colours >> 31) != 0 ? v.colours & 0x7fffffffu : v.colours & 1023u;
    if (!half(v.pos.x, 1024, x) || !half(v.pos.y, 1024, y) || !half(v.pos.z, 1024, z) || !half(v.u, 4096, s) || !half(v.v, 4096, t)) return false;
    if (v.layer >> kLayerBits != 0) return false;  // (one that moves)
    out = {x | y << 16, z | v.layer << 16, s | t << 16, colour};
    return true;
}

void still_meshes(const WorldLevel& level, const WorldMeshes& m, StillMeshes& out) {
    constexpr std::uint32_t kNone = ~0u;
    out.vertices.clear(), out.indices.clear(), out.step_indices.clear();
    out.ranges.assign(m.ranges.size(), {});
    const bool steps = m.step_ranges.size() >= m.ranges.size() * kWorldSteps;
    out.steps.assign(steps ? m.ranges.size() * kWorldSteps : 0, {});
    std::vector<std::uint32_t> table;  // the range's vertices by their hash, open addressing
    const auto range = [&](std::uint32_t k) {
        const Range& a = m.ranges[k];
        if (a.index_count == 0 || out.ranges[k].index_count != 0) return;
        const std::size_t vertices = out.vertices.size(), indices = out.indices.size();
        std::size_t size = 16;
        while (size < 2 * std::size_t{a.index_count}) size *= 2;
        table.assign(size, kNone);
        const auto put = [&](std::span<const std::uint32_t> from, std::vector<std::uint32_t>& to) {  // false: one that does not fit
            for (std::size_t i = 0; i + 2 < from.size(); i += 3) {
                StillVertex v[3];
                for (int j = 0; j < 3; ++j)
                    if (!still_vertex(m.vertices[static_cast<std::size_t>(std::int64_t{a.vertex_base} + from[i + j])], v[j])) return false;
                const auto same = [](const StillVertex& p, const StillVertex& q) { return p.xy == q.xy && ((p.z_layer ^ q.z_layer) & 0xffffu) == 0; };
                if (same(v[0], v[1]) || same(v[1], v[2]) || same(v[0], v[2])) continue;  // (a strip's turn: nothing to draw)
                for (const StillVertex& p : v) {
                    std::size_t at = hash(p) & (size - 1);
                    while (table[at] != kNone && !(out.vertices[table[at]] == p)) at = (at + 1) & (size - 1);
                    if (table[at] == kNone) table[at] = static_cast<std::uint32_t>(out.vertices.size()), out.vertices.push_back(p);
                    to.push_back(table[at]);
                }
            }
            return true;
        };
        if (!put(m.indices.subspan(a.first_index, a.index_count), out.indices)) {
            out.vertices.resize(vertices), out.indices.resize(indices);
            return;
        }
        out.ranges[k] = {static_cast<std::uint32_t>(indices), static_cast<std::uint32_t>(out.indices.size() - indices)};
        for (std::size_t n = k * std::size_t{kWorldSteps}; steps && n < (k + std::size_t{1}) * kWorldSteps; ++n) {  // (corners of its own: every one is in the table)
            const std::size_t first = out.step_indices.size();
            put(m.step_indices.subspan(m.step_ranges[n].first_index, m.step_ranges[n].index_count), out.step_indices);
            out.steps[n] = {static_cast<std::uint32_t>(first), static_cast<std::uint32_t>(out.step_indices.size() - first)};
        }
    };
    for (const WorldClass& c : level.classes) {
        if (c.kind == WorldKind::Terrain || c.mesh >= m.meshes.size()) continue;
        for (std::size_t part = 0; part < 3; ++part) {
            const Mesh::Span& s = m.meshes[c.mesh].part[part];
            for (std::uint32_t k = s.first; k < s.first + s.count; ++k) range(k);
        }
    }
}

}  // namespace rac::scene
