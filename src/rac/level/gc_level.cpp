#include <rac/level/gc_level.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <utility>

namespace rac::level {

using namespace scene;

namespace {

constexpr float kUnit = 1.0f / 1024.0f;
constexpr float kAnywhere = 3.0e38f;
constexpr std::uint32_t kMostClasses = 4096, kMostChunks = 8192;
constexpr std::uint8_t kAlways = 255;  // a zone past the game's 128, always seen

// What is outside the memory reads as 0
struct Ram {
    std::span<const std::uint8_t> bytes;
    template <class T>
    T get(std::uint32_t at) const {
        T v{};
        if (std::size_t{at} + sizeof(T) <= bytes.size()) std::memcpy(&v, bytes.data() + at, sizeof(T));
        return v;
    }
    std::uint32_t u32(std::uint32_t at) const { return get<std::uint32_t>(at); }
    std::uint16_t u16(std::uint32_t at) const { return get<std::uint16_t>(at); }
    std::int16_t s16(std::uint32_t at) const { return get<std::int16_t>(at); }
    std::uint8_t u8(std::uint32_t at) const { return get<std::uint8_t>(at); }
    float f32(std::uint32_t at) const { return get<float>(at); }
    Vec3 vec3(std::uint32_t at) const { return {f32(at), f32(at + 4), f32(at + 8)}; }
    std::uint32_t count(std::uint32_t variable, std::uint32_t most) const {
        const std::uint32_t n = variable != 0 ? u32(variable) : 0;
        return n <= most ? n : 0;
    }
};
Vec3 times(const Vec3& v, float k) { return {v.x * k, v.y * k, v.z * k}; }

// ---- the records ----
// A tie class: +0x10 its details' three distances, +0x20 its first instance, +0x3c flags (9: not drawn, 6: how it sways), +0x3e its
// instances, +0x40 its scale, +0x80 its box's corners in its vertices' unit. An instance: its bounding sphere, +0x10 its zone's groups, +0x11 the zone, +0x12 its placement's
// number, +0x1c its draw distance in sixteens, +0x1e flags (4: not drawn)
std::uint32_t first_tie(const Ram& m, const GcTables& t, std::uint32_t cls) {
    const std::uint32_t first = m.u32(cls + 0x20);
    return t.tie_instances != 0 ? m.u32(t.tie_instances) + 0x20 * first : first;
}
WorldClass tie_class(const Ram& m, const GcTables& t, std::uint32_t cls) {
    const std::uint16_t flags = m.u16(cls + 0x3c);
    WorldClass k;
    k.kind = WorldKind::Tie;
    k.hidden = (flags & 9) != 0;
    k.sway = static_cast<std::uint8_t>(flags >> 1 & 3);
    k.instance_count = m.u16(cls + 0x3e);
    k.max_distance = static_cast<float>(m.u32(t.tie_most) >> 4) * 16.0f;
    for (std::uint32_t j = 0; j < 3; ++j) k.lod[j] = m.f32(cls + 0x10 + 4 * j);
    for (std::uint32_t j = 0; j < 8; ++j) k.box.corner[j] = times(m.vec3(cls + 0x80 + 16 * j), m.f32(cls + 0x40) * kUnit);
    k.cutout = t.tie_cutout;
    return k;
}
void tie_instance(const Ram& m, std::uint32_t at, WorldInstance& in) {
    in.bounds = {m.vec3(at), m.f32(at + 12)};
    in.distance = static_cast<float>(m.u8(at + 0x1c)) * 16.0f;
    in.zone = m.u8(at + 0x11);
    in.zone_groups = (m.u8(at + 0x1e) & 4) != 0 ? std::uint8_t{0} : m.u8(at + 0x10);
}
// A shrub class: +0x14 flags (1: not drawn, 6: how it sways), +0x16 its instances, +0x18 the first one's record, +0x1c its far picture. A
// record: its bounding sphere, +0x10 its draw distance, +0x16 1: not drawn, +0x17 where the picture starts, +0x18 its number: of its
// placement (+0x1c the picture's colour, +0x2c its size's halves in 4096ths, +0x3c its scale) and of its 24 colours
WorldClass shrub_class(const Ram& m, const GcTables& t, std::uint32_t cls) {
    const std::uint16_t flags = m.u16(cls + 0x14);
    WorldClass k;
    k.kind = WorldKind::Shrub;
    k.hidden = (flags & 1) != 0;
    k.sway = static_cast<std::uint8_t>(flags >> 1 & 3);
    k.instance_count = m.u16(cls + 0x16);
    k.max_distance = m.f32(t.shrub_most);
    k.has_far = m.u32(cls + 0x1c) != 0;
    k.cutout = t.shrub_cutout;
    return k;
}
// (what the game takes away while it plays -- RAC2's level 22: the signs and pylons broken in the fight -- it leaves in its lists, with
// an alpha of 0 in all of its colours)
bool shrub_gone(const Ram& m, std::uint32_t colours) {
    for (std::uint32_t i = 0; i < 24; ++i)
        if (m.u8(colours + 4 * i + 3) != 0) return false;
    return true;
}
void shrub_instance(const Ram& m, const GcTables& t, std::uint32_t at, WorldInstance& in) {
    in.bounds = {m.vec3(at), m.f32(at + 12)};
    in.distance = m.f32(at + 0x10);
    in.far_switch = static_cast<float>(m.u8(at + 0x17));
    in.zone = kAlways;
    in.zone_groups = (m.u8(at + 0x16) & 1) != 0 || shrub_gone(m, m.u32(t.shrub_colours) + 0x60 * m.u16(at + 0x18)) ? std::uint8_t{0} : std::uint8_t{0xff};
}
// A chunk of the ground: its bounding sphere in 1024ths, +0x10 its data, +0x1e its colours there, +0x27 always the coarsest detail,
// +0x38 its box's corners in the data in 16ths, +0x3a its zone's groups, +0x3b the zone
WorldClass ground(const Ram& m, const GcTables& t, std::uint32_t count) {
    WorldClass k;
    k.kind = WorldKind::Terrain;
    k.instance_count = count;
    k.max_distance = m.f32(t.terrain_most) * kUnit;
    for (std::uint32_t j = 0; j < 3; ++j) k.lod[j] = static_cast<float>(m.get<std::int32_t>(t.terrain_lods + 4 * (2 - j))) * kUnit;
    return k;
}
void chunk_instance(const Ram& m, std::uint32_t at, WorldInstance& in) {
    in.bounds = {times(m.vec3(at), kUnit), m.f32(at + 12) * kUnit};
    in.distance = kAnywhere;
    in.far_switch = static_cast<float>(m.u8(at + 0x27));
    in.zone = m.u8(at + 0x3b);
    in.zone_groups = m.u8(at + 0x3a);
}

Placement tie_place(const Ram& m, const GcTables& t, std::uint32_t at) {
    const std::uint32_t place = m.u32(t.tie_places) + 0x40u * m.u16(at + 0x12);
    return {m.vec3(place), m.vec3(place + 0x10), m.vec3(place + 0x20), m.vec3(place + 0x30)};
}
Placement shrub_place(const Ram& m, const GcTables& t, std::uint32_t at) {
    const std::uint32_t place = m.u32(t.shrub_places) + 0x40u * m.u16(at + 0x18);
    const float scale = m.f32(place + 0x3c);
    return {times(m.vec3(place), scale), times(m.vec3(place + 0x10), scale), times(m.vec3(place + 0x20), scale), m.vec3(place + 0x30)};
}

// Every class and instance, in the order of GcLevel::classes: `cls`(kind, number, address, class), then `each`(address, its class) for its
// instances
template <class C, class I>
void walk(const Ram& m, const GcTables& t, C cls, I each) {
    const std::uint32_t ties = m.count(t.tie_count, kMostClasses), shrubs = m.count(t.shrub_count, kMostClasses), chunks = m.count(t.terrain_count, kMostChunks);
    for (std::uint32_t i = 0; i < ties; ++i) {
        const std::uint32_t c = m.u32(t.tie_classes + 4 * i);
        const WorldClass k = tie_class(m, t, c);
        cls(kTies, i, c, k);
        const std::uint32_t at = first_tie(m, t, c);
        for (std::uint32_t n = 0; n < k.instance_count; ++n) {
            WorldInstance in;
            tie_instance(m, at + 0x20 * n, in);
            each(kTies, at + 0x20 * n, in);
        }
    }
    for (std::uint32_t i = 0; i < shrubs; ++i) {
        const std::uint32_t c = m.u32(t.shrub_classes + 4 * i);
        const WorldClass k = shrub_class(m, t, c);
        cls(kShrubs, i, c, k);
        const std::uint32_t at = m.u32(c + 0x18);
        for (std::uint32_t n = 0; n < k.instance_count; ++n) {
            WorldInstance in;
            shrub_instance(m, t, at + 0x20 * n, in);
            each(kShrubs, at + 0x20 * n, in);
        }
    }
    if (chunks == 0) return;
    cls(kTerrain, 0u, 0u, ground(m, t, chunks));
    const std::uint32_t at = m.u32(t.terrain);
    for (std::uint32_t n = 0; n < chunks; ++n) {
        WorldInstance in;
        chunk_instance(m, at + 0x40 * n, in);
        each(kTerrain, at + 0x40 * n, in);
    }
}

// ---- the GS's memory: pages of 8 KB, their blocks and what is in those in its own order ----
constexpr std::uint32_t kGsMemory = 4u << 20;
std::uint32_t spread(std::uint32_t v) { return (v & 1) | (v & 2) << 1 | (v & 4) << 2; }  // v's bits, every other one
std::uint32_t colour_at(std::uint32_t block, std::uint32_t width, std::uint32_t x, std::uint32_t y) {  // PSMCT32
    const std::uint32_t page = x / 64 + y / 32 * std::max(width, 1u), bx = x % 64 / 8, by = y % 32 / 8;
    const std::uint32_t in = (y % 8 / 2) * 16 + (x % 8 / 2) * 4 + (y & 1) * 2 + (x & 1);
    return ((block * 64 + page * 2048 + (spread(bx) | spread(by) << 1) * 64 + in) * 4) & (kGsMemory - 1);
}
std::uint32_t index_at(std::uint32_t block, std::uint32_t width, std::uint32_t x, std::uint32_t y) {  // PSMT8
    static constexpr std::uint8_t kColumn[2][4][16] = {
        {{0, 4, 16, 20, 32, 36, 48, 52, 2, 6, 18, 22, 34, 38, 50, 54},
         {8, 12, 24, 28, 40, 44, 56, 60, 10, 14, 26, 30, 42, 46, 58, 62},
         {33, 37, 49, 53, 1, 5, 17, 21, 35, 39, 51, 55, 3, 7, 19, 23},
         {41, 45, 57, 61, 9, 13, 25, 29, 43, 47, 59, 63, 11, 15, 27, 31}},
        {{32, 36, 48, 52, 0, 4, 16, 20, 34, 38, 50, 54, 2, 6, 18, 22},
         {40, 44, 56, 60, 8, 12, 24, 28, 42, 46, 58, 62, 10, 14, 26, 30},
         {1, 5, 17, 21, 33, 37, 49, 53, 3, 7, 19, 23, 35, 39, 51, 55},
         {9, 13, 25, 29, 41, 45, 57, 61, 11, 15, 27, 31, 43, 47, 59, 63}}};
    const std::uint32_t page = x / 128 + y / 64 * std::max(width / 2, 1u), bx = x % 128 / 16, by = y % 64 / 16;
    const std::uint32_t column = y % 16 / 4;
    return (block * 256 + page * 8192 + (spread(bx) | spread(by) << 1) * 256 + column * 64 + kColumn[column & 1][y % 4][x % 16]) & (kGsMemory - 1);
}

}  // namespace

bool names_of(const formats::LevelCore& core, GcSource& out, std::string& error) {
    out.ties.clear(), out.shrubs.clear(), out.shrub_names.clear(), out.chunk_names.clear();
    for (const formats::ClassRecord& c : core.tie_classes) out.ties.push_back(c.textures);
    for (const formats::ClassRecord& c : core.shrub_classes) {
        out.shrubs.push_back(c.textures);
        auto& names = out.shrub_names.emplace_back();
        formats::ShrubClass k;
        if (c.offset == 0) continue;
        if (!formats::read_shrub_class(core.data, c.offset, c.offset, k, error)) return false;
        for (const formats::ShrubPacket& p : k.packets) names.push_back(p.names);
    }
    std::vector<formats::TerrainChunk> chunks;
    if (!formats::read_terrain(core.data, core.tfrags, true, chunks, error)) return false;
    for (const formats::TerrainChunk& c : chunks) out.chunk_names.push_back(c.names);
    return true;
}
void names_of(const mrpw::World& world, GcSource& out) {
    Remap none;
    none.fill(0xff);
    out.ties.clear(), out.shrubs.clear(), out.shrub_names.clear(), out.chunk_names.clear();
    const auto room = [](auto& in, std::size_t i, const auto& empty) -> auto& {
        if (i >= in.size()) in.resize(i + 1, empty);
        return in[i];
    };
    for (const mrpw::TieClass& c : world.ties) room(out.ties, c.index, none) = c.texture_remap;
    for (const mrpw::ShrubClass& c : world.shrubs) {
        room(out.shrubs, c.index, none) = c.texture_remap;
        auto& names = room(out.shrub_names, c.index, std::vector<std::vector<std::uint8_t>>{});
        for (const mrpw::ShrubPacket& p : c.packets) {
            auto& own = names.emplace_back();
            for (const mrpw::TexturePrim& t : p.textures) own.push_back(static_cast<std::uint8_t>(t.local_texture));
        }
    }
    for (const mrpw::TfragEntry& e : world.tfrags) {
        auto& names = room(out.chunk_names, e.index, std::vector<std::uint32_t>{});
        for (const mrpw::TexturePrim& t : e.textures) names.push_back(static_cast<std::uint32_t>(t.texture));
    }
}

void far_pictures(std::span<const std::uint8_t> memory, std::span<const std::uint8_t> gs, const GcTables& t, GcSource& source) {
    const Ram m{memory};
    const std::uint32_t count = m.count(t.shrub_count, kMostClasses);
    source.pictures.assign(count, -1);
    if (gs.size() < kGsMemory || source.textures == nullptr) return;
    std::vector<formats::Texture>& out = source.textures->of[kFar];
    std::map<std::pair<std::uint64_t, std::uint64_t>, std::int32_t> seen;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t rec = m.u32(m.u32(t.shrub_classes + 4 * i) + 0x1c);
        if (rec == 0) continue;
        std::uint64_t tex0 = 0, tex1 = 0, mip1 = 0;
        for (std::uint32_t q = 1; q < 4; ++q) {  // (register writes, their last bit the context)
            const std::uint64_t v = m.get<std::uint64_t>(rec + 16 * q);
            switch (m.u8(rec + 16 * q + 8) & 0xfe) {
                case 0x06: tex0 = v; break;
                case 0x14: tex1 = v; break;
                case 0x34: mip1 = v; break;
                default: break;
            }
        }
        const std::uint32_t across = tex0 >> 26 & 15, down = tex0 >> 30 & 15;
        if ((tex0 >> 20 & 63) != 0x13 || (tex0 >> 51 & 15) != 0 || across > 10 || down > 10) continue;  // (8 bits, a palette of 32)
        const auto [it, fresh] = seen.insert({{tex0, mip1}, static_cast<std::int32_t>(out.size())});
        source.pictures[i] = it->second;
        if (!fresh) continue;
        formats::Texture& p = out.emplace_back();
        p.index = static_cast<std::uint32_t>(out.size() - 1);
        p.width = 1u << across, p.height = 1u << down;
        const std::uint32_t palette = tex0 >> 37 & 0x3fff;
        for (std::uint32_t e = 0; e < 256; ++e) std::memcpy(&p.palette[e], gs.data() + colour_at(palette, 1, e & 15, e >> 4), 4);
        const std::uint32_t levels = std::min<std::uint32_t>(tex1 >> 2 & 7, 3) + 1;
        for (std::uint32_t l = 0; l < levels && p.width >> l != 0 && p.height >> l != 0; ++l) {
            const std::uint64_t where = l == 0 ? tex0 : mip1 >> (20 * (l - 1));
            std::vector<std::uint8_t>& px = p.mips.emplace_back();
            for (std::uint32_t y = 0; y < p.height >> l; ++y)
                for (std::uint32_t x = 0; x < p.width >> l; ++x) px.push_back(gs[index_at(where & 0x3fff, where >> 14 & 63, x, y)]);
        }
    }
}

std::uint64_t GcLevel::key_of(std::span<const std::uint8_t> memory, const GcTables& t) {
    const Ram m{memory};
    std::uint64_t h = 0xcbf29ce484222325ull;
    const auto add = [&](std::uint64_t v) { h = (h ^ v) * 0x100000001b3ull; };
    for (const std::uint32_t a : {t.tie_count, t.tie_places, t.tie_instances, t.shrub_count, t.shrub_places, t.shrub_colours, t.terrain, t.terrain_count}) add(a != 0 ? m.u32(a) : 0);
    for (std::uint32_t i = 0, n = m.count(t.tie_count, kMostClasses); i < n; ++i) {
        const std::uint32_t c = m.u32(t.tie_classes + 4 * i);
        add(c), add(m.u32(c + 0x20)), add(m.u16(c + 0x3e));
        for (std::uint32_t k = 0; k < 16; k += 4) add(m.u32(c + 0x50 + k));
    }
    for (std::uint32_t i = 0, n = m.count(t.shrub_count, kMostClasses); i < n; ++i) {
        const std::uint32_t c = m.u32(t.shrub_classes + 4 * i);
        add(c), add(m.u32(c + 0x18)), add(m.u16(c + 0x16));
        for (std::uint32_t k = 0; k < 16; k += 4) add(m.u32(c + k));
    }
    const std::uint32_t chunks = m.count(t.terrain_count, kMostChunks), at = chunks != 0 ? m.u32(t.terrain) : 0;
    for (std::uint32_t i = 0; i < chunks; ++i)
        for (std::uint32_t k = 0; k < 20; k += 4) add(m.u32(at + 0x40 * i + k));
    return h;
}

bool GcLevel::load(std::span<const std::uint8_t> memory, const GcTables& t, GcSource source, std::string& error) {
    *this = {};
    if (source.textures == nullptr) return error = "no textures", false;
    const Ram m{memory};
    auto made = std::make_shared<LevelModel>();
    const std::uint32_t shrub_count = m.count(t.shrub_count, kMostClasses), chunk_count = m.count(t.terrain_count, kMostChunks);
    ties_.resize(m.count(t.tie_count, kMostClasses));
    std::vector<formats::ShrubClass> shrubs(shrub_count);
    std::vector<formats::TerrainChunk> chunks(chunk_count);
    Remap none;
    none.fill(0xff);
    const auto of = [&](const std::vector<Remap>& all, std::size_t i) -> const Remap& { return i < all.size() ? all[i] : none; };
    MeshBuilder& mesh = made->mesh;
    if (t.tie_mirror != 0) mesh.facing_scale = m.f32(t.tie_mirror), mesh.facing_offset = m.f32(t.tie_mirror + 4);
    if (const std::uint32_t at = t.tie_matrices != 0 ? m.u32(t.tie_matrices) : 0, size = MeshBuilder::kMatrices * 16; at != 0 && std::size_t{at} + size * 4 <= memory.size())
        mesh.moves = colours.watch(memory, at, size, false) == 0;  // (the table's first run)
    std::string why;
    for (std::uint32_t i = 0; i < ties_.size(); ++i) {
        const std::uint32_t c = m.u32(t.tie_classes + 4 * i);
        if (m.u16(c + 0x3e) == 0) continue;
        if (formats::read_tie_class(memory, c, 0, ties_[i], why, t.tie_mirror != 0 ? formats::TieLayout::Rac2 : formats::TieLayout::Rac3)) mesh.note(ties_[i], of(source.ties, i));
        else left_out.push_back("tie class " + std::to_string(i) + ": " + why), ties_[i] = {};
    }
    for (std::uint32_t i = 0; i < shrub_count; ++i) {
        const std::uint32_t c = m.u32(t.shrub_classes + 4 * i);
        if (m.u16(c + 0x16) == 0) continue;
        if (formats::read_shrub_class(memory, c, 0, shrubs[i], why)) {
            for (std::size_t p = 0; p < shrubs[i].packets.size(); ++p) {
                auto& names = shrubs[i].packets[p].names;
                for (std::size_t k = 0; k < names.size(); ++k)
                    names[k] = i < source.shrub_names.size() && p < source.shrub_names[i].size() && k < source.shrub_names[i][p].size() ? source.shrub_names[i][p][k] : 0xff;
            }
            mesh.note(shrubs[i], of(source.shrubs, i));
        } else left_out.push_back("shrub class " + std::to_string(i) + ": " + why), shrubs[i] = {};
    }
    for (std::uint32_t i = 0; i < chunk_count; ++i) {
        const std::uint32_t at = m.u32(t.terrain) + 0x40 * i;
        if (formats::read_terrain_chunk(memory, at, m.u32(at + 0x10), chunks[i], why)) {
            auto& names = chunks[i].names;
            for (std::size_t k = 0; k < names.size(); ++k) names[k] = i < source.chunk_names.size() && k < source.chunk_names[i].size() ? source.chunk_names[i][k] : ~0u;
            mesh.note(chunks[i]);
        } else left_out.push_back("chunk " + std::to_string(i) + ": " + why), chunks[i] = {};
    }
    const Textures textures = source.textures->all();
    mesh.arrange(textures, source.textures->level);

    std::array<std::array<float, 4>, 8> corner{};
    if (t.shrub_corners != 0)
        for (std::uint32_t q = 0; q < 32; ++q) corner[q / 4][q % 4] = m.f32(t.shrub_corners + 4 * q);
    std::uint32_t number = 0, kind_class = 0;
    Vec3 picture;  // (the class's: its width, its height)
    walk(
        m, t,
        [&](Kind kind, std::uint32_t i, std::uint32_t c, WorldClass k) {
            k.first_instance = static_cast<std::uint32_t>(instances.size());
            k.mesh = static_cast<std::uint32_t>(made->meshes.size());
            number = 0, kind_class = i;
            if (kind == kTies) {
                made->meshes.push_back(mesh.tie(ties_[i], of(source.ties, i)));
                made->shines.resize(made->meshes.size());
                made->shines.back() = mesh.shine(ties_[i], of(source.ties, i));
                records_.push_back({first_tie(m, t, c), k.instance_count, k.first_instance});
            } else if (kind == kShrubs) {
                made->meshes.push_back(mesh.shrub(shrubs[i], of(source.shrubs, i)));
                const std::uint32_t far = m.u32(c + 0x1c);
                picture = k.has_far ? m.vec3(far + 4) : Vec3{};  // its width, its height, how far up
                if (k.has_far && i < source.pictures.size() && source.pictures[i] >= 0 && picture.y != 0.0f) {
                    // One class can have both camera-facing and fixed pictures. The latter use
                    // the placement's basis and scale, with no packed width or height.
                    std::array<Vec3, 4> local{};
                    if (t.local_shrub_quads) {
                        for (std::uint32_t j = 0; j < 4; ++j) {
                            const auto v = m.vec3(far + 0x40 + 16 * j);
                            local[j] = times({v.x, v.y * picture.x, v.z * picture.y + picture.z}, kUnit);
                        }
                    }
                    made->meshes.back().part[static_cast<std::size_t>(Part::Far)] =
                        mesh.picture(static_cast<std::uint32_t>(source.pictures[i]), corner, picture.z / picture.y, local);
                }
            } else {
                for (const formats::TerrainChunk& q : chunks) made->meshes.push_back(mesh.chunk(q));
            }
            classes.push_back(k);
        },
        [&](Kind kind, std::uint32_t at, WorldInstance in) {
            Placement p;
            StandIn s;
            if (kind == kTies) {
                p = tie_place(m, t, at);
                // (RAC2's cull sways every tie with the phase 0: its a3 >> 9 is always 0 there)
                in.phase = t.tie_mirror != 0 ? 0 : static_cast<std::uint16_t>(instances.size() * 37 & 511);
                in.colours = colours.add_tie(ties_[kind_class]);
                tie_class_of_.push_back(kind_class);
            } else if (kind == kShrubs) {
                const std::uint32_t own = m.u16(at + 0x18), place = m.u32(t.shrub_places) + 0x40 * own;
                const float k = m.f32(place + 0x3c) / 4096.0f;
                const std::uint32_t size = m.u32(place + 0x2c);
                p = shrub_place(m, t, at);
                s = {picture.x * static_cast<float>(size & 0xffff) * k, picture.y * static_cast<float>(size >> 16) * k, (m.u32(place + 0x1c) & 0xffffff) | 0x80000000u, 0};
                s.local = t.local_shrub_quads && size == 0;
                in.phase = static_cast<std::uint16_t>(place & 511);
                in.colours = colours.watch(memory, m.u32(t.shrub_colours) + 0x60 * own, 24, true);
            } else {
                const std::uint32_t data = m.u32(at + 0x10), corners = data + m.u16(at + 0x38);
                in.colours = colours.watch(memory, data + m.u16(at + 0x1e), chunks[number].colours, false);
                Box b;
                for (std::uint32_t j = 0; j < 8; ++j) b.corner[j] = {m.s16(corners + 8 * j) / 16.0f, m.s16(corners + 8 * j + 2) / 16.0f, m.s16(corners + 8 * j + 4) / 16.0f};
                made->boxes.push_back(b);
            }
            ++number;
            instances.push_back(in);
            made->placements.push_back(p);
            made->stand_ins.push_back(s);
        });
    std::sort(records_.begin(), records_.end(), [](const Records& a, const Records& b) { return a.at < b.at; });
    made->classes = classes, made->instances = instances;
    placements = made->placements;
    has_moved_.assign(instances.size(), 0);
    made->colours = colours.table();
    made->textures = std::move(source.textures);
    key_ = key_of(memory, t);
    model = std::move(made);
    refresh(memory, t);
    return true;
}

void GcLevel::refresh(std::span<const std::uint8_t> memory, const GcTables& t) {
    const Ram m{memory};
    std::size_t c = 0, i = 0;
    walk(
        m, t,
        [&](Kind, std::uint32_t, std::uint32_t, WorldClass k) {
            if (c >= classes.size()) return;
            k.first_instance = classes[c].first_instance, k.instance_count = classes[c].instance_count;
            k.mesh = classes[c].mesh;
            classes[c++] = k;
        },
        [&](Kind kind, std::uint32_t at, WorldInstance in) {
            if (i >= instances.size()) return;
            in.phase = instances[i].phase, in.colours = instances[i].colours;
            if (kind == kTies || kind == kShrubs) {  // (RAC2 turns shrubs too: the rings on the floor of its level 2)
                const Placement now = kind == kTies ? tie_place(m, t, at) : shrub_place(m, t, at);
                if (std::memcmp(&now, &placements[i], sizeof now) != 0 || std::memcmp(&in.bounds, &instances[i].bounds, sizeof in.bounds) != 0) {
                    placements[i] = now;
                    const auto n = static_cast<std::uint32_t>(i);
                    if ((has_moved_[i] & 1) == 0) moved_.push_back(n);
                    if ((has_moved_[i] & 2) == 0) ever_moved_.push_back(n);
                    has_moved_[i] = 3;
                }
            }
            instances[i++] = in;
        });
    zones.assign(256, 0);
    for (std::uint32_t z = 0; z < 128; ++z) zones[z] = m.u8(t.zones + z);
    zones[kAlways] = 0xff;
}

std::vector<scene::Moved> GcLevel::take_moved() {
    std::vector<scene::Moved> out;
    for (const std::uint32_t i : moved_) out.push_back({i, placements[i], instances[i].bounds}), has_moved_[i] &= 2;
    moved_.clear();
    return out;
}

std::vector<scene::Moved> GcLevel::all_moved() const {
    std::vector<scene::Moved> out;
    for (const std::uint32_t i : ever_moved_) out.push_back({i, placements[i], instances[i].bounds});
    return out;
}

std::uint32_t GcLevel::read_lit(std::span<const std::uint8_t> memory, const GcTables& t) {
    const Ram m{memory};
    const std::uint32_t from = m.u32(t.tie_colours);
    std::uint32_t lit = 0;
    std::vector<std::uint32_t> words;
    for (const Records& r : records_)
        for (std::uint32_t n = 0; n < r.count; ++n) {
            const std::uint32_t at = r.at + 0x20 * n, slot = m.u16(at + 0x14), detail = m.u8(at + 0x1f);
            if (slot == 0xffff || detail > 2) continue;
            const std::uint32_t tie = r.first + n;
            words.resize(ties_[tie_class_of_[tie]].colour_of[detail].size());
            const std::size_t first = from + std::size_t{16} * slot;
            if (words.empty() || first + words.size() * 4 > memory.size()) continue;
            std::memcpy(words.data(), memory.data() + first, words.size() * 4);
            lit += colours.light_detail(tie, detail, words);
        }
    return lit;
}

std::size_t GcLevel::leave_unlit(DrawList& list) const {
    std::size_t to = 0, kept = 0;  // (in place: what is kept never goes past what is read)
    for (const Group& g : list.groups) {
        const std::size_t first = to;
        const bool ties = classes[g.cls].kind == WorldKind::Tie;
        for (std::uint32_t i = g.first; i < g.first + g.count; ++i)
            if (!ties || colours.lit(list.items[i].instance, static_cast<std::uint32_t>(g.part))) list.items[to++] = list.items[i];
        if (to == first) continue;
        Group k = g;
        k.first = static_cast<std::uint32_t>(first), k.count = static_cast<std::uint32_t>(to - first);
        list.groups[kept++] = k;
    }
    const std::size_t left = list.items.size() - to;
    list.items.resize(to), list.groups.resize(kept);
    return left;
}

std::int32_t GcLevel::tie_at(std::uint32_t record) const {
    auto it = std::upper_bound(records_.begin(), records_.end(), record, [](std::uint32_t at, const Records& r) { return at < r.at; });
    while (it != records_.begin()) {
        --it;
        if (record < it->at + 0x20 * it->count) return static_cast<std::int32_t>(it->first + (record - it->at) / 0x20);
        if (it->count != 0) break;  // (classes without instances may start where another does)
    }
    return -1;
}

View read_view(std::span<const std::uint8_t> memory, const GcTables& t, const GcLevel& level) {
    const Ram m{memory};
    const Vec3 x = m.vec3(t.camera), y = m.vec3(t.camera + 0x10), z = m.vec3(t.camera + 0x20);
    View v;
    v.right = {x.x, y.x, z.x};
    v.up = {x.y, y.y, z.y};
    v.forward = {x.z, y.z, z.z};
    const Vec3 side{v.right.y * v.up.z - v.right.z * v.up.y, v.right.z * v.up.x - v.right.x * v.up.z, v.right.x * v.up.y - v.right.y * v.up.x};
    if (side.x * v.forward.x + side.y * v.forward.y + side.z * v.forward.z > 0.0f) v.up = times(v.up, -1.0f);  // (the block's second axis goes down, as the GS's rows)
    v.eye = m.vec3(t.camera + 0x140);
    v.near_z = m.f32(t.projection + 0xa0) * kUnit;
    v.tan_x = m.f32(t.projection + 0xb0), v.tan_y = m.f32(t.projection + 0xb4);
    v.zones = level.zones;
    if (t.fog_range == 0) return v;
    v.fog_colour = {m.u8(t.fog_colour) / 255.0f, m.u8(t.fog_colour + t.fog_step) / 255.0f, m.u8(t.fog_colour + 2 * t.fog_step) / 255.0f};
    v.fog_near = m.f32(t.fog_range) * kUnit;
    v.fog_far = std::max(m.f32(t.fog_range + 4) * kUnit, v.fog_near + kUnit);
    v.fog_near_clear = std::clamp(m.f32(t.fog_clear) / 255.0f, 0.0f, 1.0f);
    v.fog_far_clear = std::clamp(m.f32(t.fog_clear + 4) / 255.0f, 0.0f, 1.0f);
    return v;
}

}  // namespace rac::level
