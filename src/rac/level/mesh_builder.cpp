#ifdef RAC_TEXTURE_PACKS
#include <rac/texture_packs/packs.h>
#endif
#include <rac/level/mesh_builder.h>

#include <algorithm>
#include <cmath>

namespace rac::level {

using scene::Mesh;
using scene::Surface;
using scene::Vec3;

namespace {

constexpr float kUnit = 1.0f / 1024.0f;
constexpr std::uint32_t kMips = 4;

// (what the GS keeps has at most the size a level's data gives)
bool whole(const formats::Texture& t) { return t.width != 0 && t.height != 0 && !t.mips.empty() && t.mips[0].size() >= std::size_t{t.width} * t.height; }
// (an alpha of 0x78 at full vertex opacity is over the alpha test's 0x60 whatever the sampling mixes)
bool opaque(const formats::Texture& t) {
    return std::all_of(t.mips[0].begin(), t.mips[0].end(), [&](std::uint8_t i) { return formats::palette_colour(t, i) >> 24 >= 0x78; });
}
std::uint32_t local(const Remap& remap, std::size_t k) { return k < remap.size() && remap[k] != 0xff ? remap[k] : ~0u; }

}  // namespace

void MeshBuilder::note(Kind kind, std::uint32_t index, formats::TextureUse use) {
    const auto [it, fresh] = levels_[kind].insert({index, use.levels});
    if (!fresh) it->second = std::min<std::uint32_t>(it->second, use.levels);
}
void MeshBuilder::note(const formats::TieClass& c, const Remap& remap) {
    for (std::size_t k = 0; k < c.textures.size(); ++k) note(kTies, local(remap, k), c.textures[k]);
    for (const auto& d : c.details)
        for (const formats::TiePacket& p : d)
            if (p.second.mirror != formats::TieMirror::None)
                for (const formats::TieStrip& s : p.strips) pictures_[local(remap, p.second.textures[s.slot])] = -1;
}
void MeshBuilder::note(const formats::ShrubClass& c, const Remap& remap) {
    for (const formats::ShrubPacket& p : c.packets)
        for (std::size_t k = 0; k < p.textures.size(); ++k) note(kShrubs, local(remap, p.names[k]), p.textures[k]);
}
void MeshBuilder::note(const formats::TerrainChunk& c) {
    for (std::size_t k = 0; k < c.textures.size(); ++k) note(kTerrain, c.names[k], c.textures[k]);
}
void MeshBuilder::note(const formats::MobyClass& c, const Remap& remap) {
    for (const formats::MobyDetail& d : c.details)
        for (const formats::MobyPart& p : d.parts)
            if (p.texture >= 0) note(kMobys, local(remap, static_cast<std::size_t>(p.texture)), p.use);
}

void MeshBuilder::arrange(const Textures& all, [[maybe_unused]] int level) {
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::size_t> by_size;
#ifdef RAC_TEXTURE_PACKS
    packs::Batch batch(all[kMobys].empty() ? "world" : "models", level, 128u << 20, 50);
    if (batch)
        for (std::uint32_t k = 0; k < kKinds; ++k)
            for (std::uint32_t i = 0; i < all[k].size(); ++i) {
                const auto known = levels_[k].find(i);
                if (whole(all[k][i])) batch.add(all[k][i], known != levels_[k].end() ? known->second : kMips);
            }
    replacements_.clear();
#endif
    for (std::uint32_t k = 0; k < kKinds; ++k) {
        place_[k].assign(all[k].size(), {});
        for (std::uint32_t i = 0; i < all[k].size(); ++i) {
            const formats::Texture& t = all[k][i];
            if (!whole(t)) continue;
            auto w = t.width, h = t.height;
            bool solid = opaque(t);
#ifdef RAC_TEXTURE_PACKS
            if (auto img = batch.get(t)) {
                w = img->w;
                h = img->h;
                solid = img->opaque;
                replacements_[{k,i}] = std::move(img);
            }
#endif
            const auto [it, fresh] = by_size.insert({{w, h}, arrays.size()});
            if (fresh) arrays.push_back({w, h, {}});
            Array& a = arrays[it->second];
            place_[k][i] = {static_cast<std::int32_t>(it->second), static_cast<std::uint32_t>(a.layers.size()), solid};
            a.layers.push_back({k, i});
        }
    }
    for (auto& [i, array] : pictures_) {
        if (i >= all[kTies].size() || !whole(all[kTies][i])) continue;
        array = static_cast<std::int32_t>(arrays.size());
        arrays.push_back({all[kTies][i].width, all[kTies][i].height, {{kTies, i}}});
    }
    if (all[kMobys].empty()) return;
    const auto [it, fresh] = by_size.insert({{8, 8}, arrays.size()});
    if (fresh) arrays.push_back({8, 8, {}});
    none_ = {static_cast<std::int32_t>(it->second), static_cast<std::uint32_t>(arrays[it->second].layers.size()), true};
    arrays[it->second].layers.push_back({kKinds, 0});
}
MeshBuilder::Place MeshBuilder::place(Kind kind, std::uint32_t index) const { return index < place_[kind].size() ? place_[kind][index] : Place{}; }

std::uint16_t MeshBuilder::use(std::uint32_t array, std::uint8_t clamp) {
    const auto [it, fresh] = use_of_.insert({{array, clamp}, static_cast<std::uint16_t>(textures.size())});
    if (fresh) textures.push_back({array, clamp});
    return it->second;
}

Mesh::Span MeshBuilder::end_part() {
    Mesh::Span s{static_cast<std::uint32_t>(ranges.size()), 0};
    for (const auto& [key, v] : part_) {
        const auto [array, clamp, covers, adds] = key;
        ranges.push_back({static_cast<std::uint32_t>(indices.size()), static_cast<std::uint32_t>(v.size()), 0, use(static_cast<std::uint32_t>(array), clamp), adds != 0 ? Surface::Add : covers ? Surface::Opaque : Surface::Cutout, true, adds != 0 ? adds : 1.0f, adds == 0 || covers});
        indices.insert(indices.end(), v.begin(), v.end());
        ++s.count;
    }
    part_.clear();
    return s;
}

template <class Strip, class V>
void MeshBuilder::strip(const Strip& s, const Place& at, std::uint8_t clamp, V vertex) {
    std::vector<std::uint32_t>* to = at.array >= 0 ? &part_[{at.array, clamp, at.opaque, at.adds}] : nullptr;
    for (std::size_t i = 2; i < s.vertices.size(); ++i) {
        const std::uint16_t a = s.vertices[i - 2], b = s.vertices[i - 1], c = s.vertices[i];
        if (a == b || b == c || a == c) continue;
        if (to == nullptr) ++left_out;
        else to->insert(to->end(), {vertex(a), vertex(b), vertex(c)});
    }
    if (to != nullptr && to->empty()) part_.erase({at.array, clamp, at.opaque, at.adds});
}

Mesh MeshBuilder::tie(const formats::TieClass& c, const Remap& remap) {
    Mesh m;
    const float unit = c.scale * kUnit;
    const auto of = [&](const std::array<std::int16_t, 3>& p) { return Vec3{p[0] * unit, p[1] * unit, p[2] * unit}; };
    for (std::size_t d = 0; d < 3; ++d) {
        std::size_t word = 0;
        for (const formats::TiePacket& p : c.details[d]) {
            std::map<std::pair<std::uint16_t, std::uint32_t>, std::uint32_t> made;  // (the packet's vertex, the layer)
            const bool moved = p.matrix >= 0 && moves && p.matrix < static_cast<int>(kMatrices);
            moving += p.matrix >= 0, still += p.matrix >= 0 && !moved;
            for (const formats::TieStrip& s : p.strips) {
                Place at = place(kTies, local(remap, s.texture));
                at.opaque = at.opaque || (s.texture < c.textures.size() && c.textures[s.texture].covers);
                at.adds = s.texture < c.textures.size() ? c.textures[s.texture].adds : 0.0f;
                strip(s, at, s.texture < c.textures.size() ? c.textures[s.texture].clamp : std::uint8_t{0}, [&](std::uint16_t i) {
                    const auto [it, fresh] = made.insert({{i, at.layer}, static_cast<std::uint32_t>(vertices.size())});
                    if (!fresh) return it->second;
                    const formats::TieVertex& k = p.vertices[i];
                    const float q = k.stq[2] != 0 ? k.stq[2] : 4096.0f;
                    scene::Vertex v;
                    v.pos = of(k.pos), v.morph = of(k.morph);
                    v.u = k.stq[0] / q, v.v = k.stq[1] / q;
                    v.colours = scene::vertex_colour(c.colour_of[d][word + i]);
                    v.layer = moved ? scene::moved_layer(at.layer, static_cast<std::uint32_t>(p.matrix)) : at.layer;
                    vertices.push_back(v);
                    return it->second;
                });
            }
            word += (p.vertices.size() + 3) & ~std::size_t{3};
        }
        m.part[d] = end_part();
    }
    return m;
}

Mesh MeshBuilder::shine(const formats::TieClass& c, const Remap& remap) {
    Mesh m;
    const float unit = c.scale * kUnit;
    const auto of = [&](const std::array<std::int16_t, 3>& p) { return Vec3{p[0] * unit, p[1] * unit, p[2] * unit}; };
    const auto clamp = [&](std::size_t k) { return k < c.textures.size() ? c.textures[k].clamp : std::uint8_t{0}; };
    struct Part {
        scene::ShineRange range;
        std::vector<std::uint32_t> indices;
    };
    for (std::size_t d = 0; d < 3; ++d) {
        std::map<std::tuple<std::uint16_t, std::uint16_t, std::uint8_t, float, bool>, Part> parts;
        std::size_t word = 0;
        for (const formats::TiePacket& p : c.details[d]) {
            const formats::TieSecond& q = p.second;
            const bool by_matrix = q.mirror == formats::TieMirror::Moving, none = q.mirror == formats::TieMirror::None || (by_matrix && (!moves || q.matrix >= kMatrices));
            moving += by_matrix, still += by_matrix && none;
            std::map<std::pair<std::uint16_t, std::uint32_t>, std::uint32_t> made;
            for (const formats::TieStrip& s : p.strips) {
                if (none) break;
                const Place at = place(kTies, local(remap, s.texture));
                const auto picture = pictures_.find(local(remap, q.textures[s.slot]));
                if (at.array < 0 || picture == pictures_.end() || picture->second < 0) {
                    ++left_out;
                    continue;
                }
                scene::ShineRange range;
                range.texture = use(static_cast<std::uint32_t>(at.array), clamp(s.texture));
                range.picture = use(static_cast<std::uint32_t>(picture->second), clamp(q.textures[s.slot]));
                range.mirror = q.mirror == formats::TieMirror::Facing ? scene::Mirror::Facing : q.mirror == formats::TieMirror::Round ? scene::Mirror::Round : by_matrix ? scene::Mirror::Moving : scene::Mirror::Normals;
                range.even = q.even, range.replaces = q.replaces, range.scale = facing_scale, range.offset = facing_offset;
                Part& part = parts[{range.texture, range.picture, static_cast<std::uint8_t>(range.mirror), range.even, range.replaces}];
                part.range = range;
                const auto vertex = [&](std::uint16_t i) {
                    const auto [it, fresh] = made.insert({{i, at.layer}, static_cast<std::uint32_t>(shine_vertices.size())});
                    if (!fresh) return it->second;
                    const formats::TieVertex& k = p.vertices[i];
                    const float w = k.stq[2] != 0 ? k.stq[2] : 4096.0f;
                    shine_vertices.push_back({of(k.pos), of(k.morph), k.stq[0] / w, k.stq[1] / w, scene::vertex_colour(c.colour_of[d][word + i]), by_matrix ? scene::moved_layer(at.layer, q.matrix) : at.layer, q.normals[i], q.colour});
                    return it->second;
                };
                for (std::size_t i = 2; i < s.vertices.size(); ++i) {
                    const std::uint16_t a = s.vertices[i - 2], b = s.vertices[i - 1], e = s.vertices[i];
                    if (a == b || b == e || a == e) continue;
                    part.indices.insert(part.indices.end(), {vertex(a), vertex(b), vertex(e)});
                }
            }
            word += (p.vertices.size() + 3) & ~std::size_t{3};
        }
        m.part[d].first = static_cast<std::uint32_t>(shine_ranges.size());
        for (auto& [key, part] : parts) {
            if (part.indices.empty()) continue;
            part.range.first_index = static_cast<std::uint32_t>(shine_indices.size()), part.range.index_count = static_cast<std::uint32_t>(part.indices.size());
            shine_indices.insert(shine_indices.end(), part.indices.begin(), part.indices.end());
            shine_ranges.push_back(part.range);
            ++m.part[d].count;
        }
    }
    return m;
}

Mesh MeshBuilder::shrub(const formats::ShrubClass& c, const Remap& remap) {
    Mesh m;
    Place at;  // (a strip before the packet's first texture has the last packet's)
    std::uint8_t clamp = 0;
    for (const formats::ShrubPacket& p : c.packets) {
        std::map<std::pair<std::uint16_t, std::uint32_t>, std::uint32_t> made;
        for (const formats::ShrubStrip& s : p.strips) {
            if (s.texture >= 0) {
                const auto k = static_cast<std::size_t>(s.texture);
                at = place(kShrubs, local(remap, p.names[k])), clamp = p.textures[k].clamp;
            }
            strip(s, at, clamp, [&](std::uint16_t i) {
                const auto [it, fresh] = made.insert({{i, at.layer}, static_cast<std::uint32_t>(vertices.size())});
                if (!fresh) return it->second;
                const formats::ShrubVertex& k = p.vertices[i];
                const float q = k.stq[2] != 0 ? k.stq[2] : 4096.0f;
                scene::Vertex v;
                v.pos = {k.pos[0] * kUnit, k.pos[1] * kUnit, k.pos[2] * kUnit};
                v.u = k.stq[0] / q, v.v = k.stq[1] / q;
                v.colours = scene::vertex_colour(k.colour < 24 ? k.colour : 0);
                v.layer = at.layer;
                vertices.push_back(v);
                return it->second;
            });
        }
    }
    m.part[0] = end_part();
    return m;
}

Mesh MeshBuilder::chunk(const formats::TerrainChunk& c) {
    Mesh m;
    for (std::size_t d = 0; d < 3; ++d) {
        const formats::TerrainDetail& t = c.details[d];
        std::vector<std::uint32_t> parent(t.records.size(), ~0u);  // a record's vertex that others go between
        const auto fill = [&](const auto& self, std::uint16_t r) -> scene::TerrainVertex {
            const formats::TerrainRecord& k = t.records[r];
            scene::TerrainVertex v;
            v.pos = {static_cast<float>(k.pos[0]) * kUnit, static_cast<float>(k.pos[1]) * kUnit, static_cast<float>(k.pos[2]) * kUnit};
            v.colour = k.colour, v.detail = k.detail;
            if (k.detail < 2)
                for (std::size_t j = 0; j < 2; ++j) {
                    std::uint32_t& made = parent[k.parents[j]];
                    if (made == ~0u) {
                        const scene::TerrainVertex p = self(self, k.parents[j]);
                        made = static_cast<std::uint32_t>(terrain.size());
                        terrain.push_back(p);
                    }
                    v.parents[j] = made;
                }
            return v;
        };
        std::map<std::tuple<std::uint16_t, std::uint32_t, std::int32_t>, std::uint32_t> made;
        for (const formats::TerrainStrip& s : t.strips) {
            const auto k = static_cast<std::size_t>(s.texture);
            const Place at = s.texture >= 0 ? place(kTerrain, c.names[k]) : Place{};
            strip(s, at, s.texture >= 0 ? c.textures[k].clamp : std::uint8_t{0}, [&](std::uint16_t i) {
                const auto key = std::make_tuple(i, at.layer, at.array);
                if (const auto it = made.find(key); it != made.end()) return it->second;
                scene::TerrainVertex v = fill(fill, t.vertices[i].record);
                v.u = t.vertices[i].u, v.v = t.vertices[i].v;
                v.layer = at.layer;
                terrain.push_back(v);
                return made[key] = static_cast<std::uint32_t>(terrain.size() - 1);
            });
        }
        m.part[d] = end_part();
    }
    return m;
}

Mesh::Span MeshBuilder::picture(std::uint32_t index, const std::array<std::array<float, 4>, 8>& corner, float up,
                                const std::array<Vec3, 4>& local) {
    const Place at = place(kFar, index);
    const auto first = static_cast<std::uint32_t>(vertices.size());
    if (at.array < 0) return end_part();
    for (std::size_t k = 0; k < 4; ++k) {
        scene::Vertex v;
        v.pos = {corner[k][0] * kUnit, corner[k][1] * kUnit, (corner[k][2] + up) * kUnit};
        v.morph = local[k];  // stand-ins never morph, so both corners fit in the same vertex
        v.u = corner[4 + k][0], v.v = corner[4 + k][1];
        v.layer = at.layer;
        vertices.push_back(v);
    }
    part_[{at.array, std::uint8_t{3}, at.opaque, at.adds}] = {first, first + 1, first + 2, first + 1, first + 3, first + 2};
    return end_part();
}

Mesh::Span MeshBuilder::moby(const formats::MobyDetail& d, const Remap& remap, std::uint32_t packet) {
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> made;  // (the detail's vertex, the layer)
    for (const formats::MobyPart& p : d.parts) {
        if (packet != kAllPackets && p.packet != packet) continue;
        Place at = p.texture >= 0 ? place(kMobys, local(remap, static_cast<std::size_t>(p.texture))) : Place{};
        if (at.array < 0) at = none_, plain += p.indices.size() / 3;
        if (at.array < 0) {
            left_out += p.indices.size() / 3;
            continue;
        }
        std::vector<std::uint32_t>& to = part_[{at.array, p.use.clamp, at.opaque, at.adds}];
        for (const std::uint32_t i : p.indices) {
            const auto [it, fresh] = made.insert({{i, at.layer}, static_cast<std::uint32_t>(objects.size())});
            if (fresh) {
                const formats::MobyVertex& k = d.vertices[i];
                scene::ObjectVertex v;
                v.pos = {static_cast<float>(k.pos[0]), static_cast<float>(k.pos[1]), static_cast<float>(k.pos[2])};
                const std::array<float, 3> n = formats::moby_normal(k.normal);
                for (std::size_t c = 0; c < 3; ++c) v.normal |= static_cast<std::uint32_t>(static_cast<std::uint8_t>(std::lround(n[c] * 127.0f))) << (8 * c);
                v.u = static_cast<float>(k.st[0]) / 4096.0f, v.v = static_cast<float>(k.st[1]) / 4096.0f;
                v.joints = k.joint[0] | std::uint32_t{k.joint[1]} << 8 | std::uint32_t{k.joint[2]} << 16;
                const auto share = [&](std::size_t w) { return static_cast<std::uint32_t>(std::min(65535L, std::lround(k.weight[w] * 65535.0f / 256.0f))); };
                if (k.joints > 1) v.weights = share(1) | (k.joints > 2 ? share(2) << 16 : 0);
                v.layer = at.layer | (k.flat ? scene::kTinted : 0);
                objects.push_back(v);
            }
            to.push_back(it->second);
        }
        if (to.empty()) part_.erase({at.array, p.use.clamp, at.opaque, at.adds});
    }
    return end_part();
}

std::uint32_t MeshBuilder::mips_of(std::uint32_t w, std::uint32_t h) {
    std::uint32_t mips = 1;
    while (mips < kMips && w >> mips != 0 && h >> mips != 0) ++mips;
    return mips;
}

void MeshBuilder::texels(std::size_t array, const Textures& all, std::vector<std::uint32_t>& out) const {
    const Array& a = arrays[array];
    const std::uint32_t mips = mips_of(a.w, a.h);
    std::size_t size = 0;  // (a layer's)
    for (std::uint32_t l = 0; l < mips; ++l) size += std::size_t{a.w >> l} * (a.h >> l);
    out.resize(size * a.layers.size());
    std::uint32_t* to = out.data();
    for (const Layer& layer : a.layers) {
        if (layer.kind == kKinds) {
            to = std::fill_n(to, size, 0xff808080u);
            continue;
        }
        const formats::Texture& t = all[layer.kind][layer.index];
#ifdef RAC_TEXTURE_PACKS
        if (!replacements_.empty()) {
            auto it = replacements_.find({layer.kind,layer.index});
            if (it != replacements_.end()) {
                for (unsigned l = 0; l < mips; ++l) {
                    packs::copy(*it->second, l, a.w >> l, a.h >> l, to, true);
                    to += size_t(a.w >> l) * (a.h >> l);
                }
                continue;
            }
        }
#endif
        const auto known = levels_[layer.kind].find(layer.index);
        const std::uint32_t own = known != levels_[layer.kind].end() ? known->second : kMips;  // (what the files have past them is another texture's)
        std::array<std::uint32_t, 256> colour;
        for (std::uint32_t i = 0; i < 256; ++i) {
            const std::uint32_t p = formats::palette_colour(t, i);
            colour[i] = (p & 0xffffff) | std::min(255u, (p >> 24) * 2) << 24;
        }
        const std::uint32_t* above = to;
        for (std::uint32_t l = 0; l < mips; ++l) {
            const std::uint32_t w = a.w >> l, h = a.h >> l;
            const std::size_t count = std::size_t{w} * h;
            if (l < own && l < t.mips.size() && t.mips[l].size() >= count) {
                const std::uint8_t* from = t.mips[l].data();
                for (std::size_t q = 0; q < count; ++q) to[q] = colour[from[q]];
            } else {  // (the one above by halves: four texels' mean, two of its bytes at a time)
                const std::uint32_t row = a.w >> (l - 1);
                constexpr std::uint32_t kEven = 0x00ff00ffu, kHalf = 0x00020002u;
                for (std::uint32_t y = 0; y < h; ++y) {
                    const std::uint32_t *p = above + std::size_t{2 * y} * row, *q = p + row;
                    std::uint32_t* line = to + std::size_t{y} * w;
                    for (std::uint32_t x = 0; x < w; ++x) {
                        const std::uint32_t i = p[2 * x], j = p[2 * x + 1], k = q[2 * x], m = q[2 * x + 1];
                        const std::uint32_t rb = (i & kEven) + (j & kEven) + (k & kEven) + (m & kEven) + kHalf;
                        const std::uint32_t ga = (i >> 8 & kEven) + (j >> 8 & kEven) + (k >> 8 & kEven) + (m >> 8 & kEven) + kHalf;
                        line[x] = (rb >> 2 & kEven) | (ga >> 2 & kEven) << 8;
                    }
                }
            }
            above = to;
            to += count;
        }
    }
}

}  // namespace rac::level
