// tests/level/dump.cpp: rac/level on a game's memory as it was dumped during play (docs/native-level.md, "The test"). It reads the level, sets it
// against the disc's and, given a GPU, draws the frame the game was drawing. What it reads is the developer's own; none is in the repository.
// Usage: dump <game> <iso> <level> <memory dump> <its tables: "name address" lines> [<GPU index> <picture.ppm>]
// LEVEL_WORLD=<its world.mrpw>: the names of the textures from there too, compared; LEVEL_WIDE=<width over height>: the picture's shape; LEVEL_LOD=<1: the game's>: how far each detail reaches; LEVEL_NO_SHINE: without what the ties mirror
#include <formats/level_container.h>
#include <rac/formats/level_core.h>
#include <rac/formats/wad_lz.h>
#include <rac/level/gc_mobys.h>
#include <rac/level/gc_particles.h>
#include <rac/level/gc_quads.h>
#include <rac/level/gc_pools.h>
#include <rac/level/gc_sea.h>
#include <rac/level/gc_sky.h>
#include <rac/level/level_drawer.h>
#include <rac/level/world_frames.h>
#include <rac/scene/shaders.h>

#include "../gpu_vk/headless.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>

namespace G = GAME_NS::formats;
namespace F = rac::formats;
namespace L = rac::level;
using namespace rac::scene;
namespace GAME_NS::formats {  // (the level container's own)
bool is_wad_lz(const std::uint8_t* b, std::size_t n) { return rac::formats::is_wad_lz(b, n); }
bool wad_lz_decompress(const std::uint8_t* b, std::size_t n, std::vector<std::uint8_t>& out) { return rac::formats::wad_lz_decompress(b, n, out); }
}  // namespace GAME_NS::formats

namespace {

std::vector<std::uint8_t> file(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
int g_bad = 0;
void check(bool good, const char* what) {
    std::printf("%s: %s\n", good ? "ok" : "WRONG", what);
    g_bad += !good;
}

struct MobyTables {
    std::uint32_t mobys = 0, moby_ring = 0, sky = 0;  // -> the mobys, 0x100 bytes each; -> the skinning records; -> the sky
    L::ParticleTables particles;
    L::QuadTables quads;
    L::SeaTables sea;
    L::PoolTables pools;
};
bool tables(const char* path, L::GcTables& t, MobyTables& mobys) {
    std::ifstream f(path);
    std::map<std::string, std::uint32_t> v;
    std::string name, at;
    while (f >> name >> at) v[name] = static_cast<std::uint32_t>(std::strtoul(at.c_str(), nullptr, 0));
#define T(n) t.n = v[#n]
    T(tie_count), T(tie_classes), T(tie_places), T(tie_most), T(tie_instances), T(tie_colours), T(tie_mirror), T(tie_matrices);
    T(shrub_count), T(shrub_classes), T(shrub_places), T(shrub_colours), T(shrub_most), T(shrub_corners);
    T(terrain), T(terrain_count), T(terrain_lods), T(terrain_most);
    T(zones), T(camera), T(projection), T(fog_colour), T(fog_step), T(fog_range), T(fog_clear);
#undef T
    mobys = {v["mobys"], v["moby_ring"], v["sky"], {v["particles"], v["particle_last"], v["particle_far"], v["particle_sine"]}, {v["shadow_count"], v["shadows"], v["quad_textures"], 0}, {v["sea_waves"], v["clock"], v["sea_shade"], v["draw_count"], v["draws"], v["draw_mobys"], v["sea"]},
             {v["pool_shapes"], v["pool_sizes"], v["pool_scale"], v["clock"], v["hero_state"], v["pool_fog_state"], v["pool_fog"], v["draw_count"], v["draws"], v["draw_mobys"], v["pool"], v["later_count"], v["later"], v["later_mobys"]}};
    return !v.empty();
}

// The GS's memory as the level's load leaves it: its blob's pages where its table says
std::vector<std::uint8_t> gs_memory(const F::LevelCore& k);

bool same(const F::TieClass& a, const F::TieClass& b) {
    if (a.scale != b.scale || a.bounds != b.bounds || a.colours != b.colours || a.colour_of != b.colour_of || a.mixes.size() != b.mixes.size()) return false;
    for (std::size_t i = 0; i < a.mixes.size(); ++i)
        if (a.mixes[i].of != b.mixes[i].of) return false;
    for (std::size_t d = 0; d < 3; ++d) {
        if (a.details[d].size() != b.details[d].size()) return false;
        for (std::size_t p = 0; p < a.details[d].size(); ++p) {
            const F::TiePacket &x = a.details[d][p], &y = b.details[d][p];
            if (x.vertices.size() != y.vertices.size() || x.strips.size() != y.strips.size()) return false;
            for (std::size_t i = 0; i < x.vertices.size(); ++i)
                if (x.vertices[i].pos != y.vertices[i].pos || x.vertices[i].morph != y.vertices[i].morph || x.vertices[i].stq != y.vertices[i].stq) return false;
            for (std::size_t i = 0; i < x.strips.size(); ++i)
                if (x.strips[i].texture != y.strips[i].texture || x.strips[i].vertices != y.strips[i].vertices) return false;
        }
    }
    return true;
}
bool same(const F::ShrubClass& a, const F::ShrubClass& b) {
    if (a.scale != b.scale || a.bounds != b.bounds || a.packets.size() != b.packets.size()) return false;
    for (std::size_t p = 0; p < a.packets.size(); ++p) {
        const F::ShrubPacket &x = a.packets[p], &y = b.packets[p];
        if (x.vertices.size() != y.vertices.size() || x.strips.size() != y.strips.size() || x.textures.size() != y.textures.size()) return false;
        for (std::size_t i = 0; i < x.vertices.size(); ++i)
            if (x.vertices[i].pos != y.vertices[i].pos || x.vertices[i].stq != y.vertices[i].stq || x.vertices[i].colour != y.vertices[i].colour) return false;
        for (std::size_t i = 0; i < x.strips.size(); ++i)
            if (x.strips[i].texture != y.strips[i].texture || x.strips[i].vertices != y.strips[i].vertices) return false;
    }
    return true;
}
bool same(const F::TerrainChunk& a, const F::TerrainChunk& b) {
    if (a.textures.size() != b.textures.size() || a.colours != b.colours) return false;
    for (std::size_t d = 0; d < 3; ++d) {
        const F::TerrainDetail &x = a.details[d], &y = b.details[d];
        if (x.records.size() != y.records.size() || x.vertices.size() != y.vertices.size() || x.strips.size() != y.strips.size()) return false;
        for (std::size_t i = 0; i < x.records.size(); ++i)
            if (x.records[i].pos != y.records[i].pos || x.records[i].colour != y.records[i].colour || x.records[i].detail != y.records[i].detail) return false;
        for (std::size_t i = 0; i < x.strips.size(); ++i)
            if (x.strips[i].texture != y.strips[i].texture || x.strips[i].vertices != y.strips[i].vertices) return false;
    }
    return true;
}

// How far an instance's vertices go out of its sphere, in radii (0: they are inside)
struct Reach {
    float most = 0, least = 1e9f;
    std::size_t over = 0, seen = 0;
    void add(float r) {
        ++seen, most = std::max(most, r), least = std::min(least, r);
        over += r > 1.02f;
    }
};
void reaches(const L::GcLevel& g, const L::LevelModel& m) {
    Reach of[3];
    for (const WorldClass& c : g.classes)
        for (std::uint32_t n = 0; n < c.instance_count; ++n) {
            const std::uint32_t i = c.first_instance + n;
            const Mesh& mesh = m.meshes[c.kind == WorldKind::Terrain ? c.mesh + n : c.mesh];
            const Placement& p = m.placements[i];
            const Sphere& s = g.instances[i].bounds;
            float far = 0;
            for (std::uint32_t r = mesh.part[0].first; r < mesh.part[0].first + mesh.part[0].count; ++r)
                for (std::uint32_t k = m.mesh.ranges[r].first_index; k < m.mesh.ranges[r].first_index + m.mesh.ranges[r].index_count; ++k) {
                    Vec3 v;
                    if (c.kind == WorldKind::Terrain) v = m.mesh.terrain[m.mesh.indices[k]].pos;
                    else {
                        const Vec3 q = m.mesh.vertices[m.mesh.indices[k]].pos;
                        v = {p.pos.x + p.ax.x * q.x + p.ay.x * q.y + p.az.x * q.z, p.pos.y + p.ax.y * q.x + p.ay.y * q.y + p.az.y * q.z, p.pos.z + p.ax.z * q.x + p.ay.z * q.y + p.az.z * q.z};
                    }
                    far = std::max(far, std::hypot(v.x - s.centre.x, v.y - s.centre.y, v.z - s.centre.z));
                }
            if (far > 0 && s.radius > 0) of[static_cast<int>(c.kind)].add(far / s.radius);
        }
    const char* name[] = {"ties", "shrubs", "chunks"};
    for (int k = 0; k < 3; ++k) std::printf("%s: %zu, their vertices up to %.3f .. %.3f of their spheres' radius, %zu past 1.02\n", name[k], of[k].seen, of[k].least, of[k].most, of[k].over);
}

// The ties' boxes, which the view is asked with: each must hold its class's mesh (along many directions, none of it past the corners)
void boxes(const L::GcLevel& g, const L::LevelModel& m) {
    std::size_t seen = 0, past = 0;
    for (std::size_t c = 0; c < g.classes.size(); ++c) {
        if (g.classes[c].kind != WorldKind::Tie) continue;
        const Mesh& mesh = m.meshes[g.classes[c].mesh];
        float worst = 0;
        for (int d = 0; d < 256; ++d) {
            const float z = 1 - (2 * static_cast<float>(d) + 1) / 256, r = std::sqrt(1 - z * z), a = 2.39996323f * static_cast<float>(d);
            const auto along = [&](const Vec3& v) { return v.x * r * std::cos(a) + v.y * r * std::sin(a) + v.z * z; };
            float box = -3.0e38f, low = 3.0e38f, far = -3.0e38f;
            for (const Vec3& k : g.classes[c].box.corner) box = std::max(box, along(k)), low = std::min(low, along(k));
            for (std::uint32_t q = mesh.part[0].first; q < mesh.part[0].first + mesh.part[0].count; ++q)
                for (std::uint32_t k = m.mesh.ranges[q].first_index; k < m.mesh.ranges[q].first_index + m.mesh.ranges[q].index_count; ++k) far = std::max(far, along(m.mesh.vertices[m.mesh.indices[k]].pos));
            worst = std::max(worst, (far - box) / std::max(box - low, 0.01f));
        }
        ++seen, past += worst > 0.02f;
        if (worst > 0.02f) std::printf("tie class %zu: its mesh is %.3f of its box's width past it\n", c, worst);
    }
    std::printf("ties' boxes: %zu, %zu do not hold their mesh\n", seen, past);
    check(past == 0, "the ties' boxes hold them");
}

// The dump's mobys as the engine's objects: those the game drew, each with its skinning record (the one whose parts are its class's)
struct Mobys {
    std::shared_ptr<const L::MobyModels> models;
    std::vector<Object> objects;
    std::vector<Placement> joints;
    ObjectList list;
};
Mobys mobys_of(const F::LevelCore& k, std::span<const std::uint8_t> memory, const MobyTables& t, const std::shared_ptr<L::OwnTextures>& textures, const View& view) {
    Mobys m;
    const bool deadlocked = k.texels == F::TexelOrder::Blocks;
    const L::MobyLayout layout = deadlocked ? L::kDeadlockedMobys : L::MobyLayout{};
    const auto word = [&](std::uint32_t at) { std::uint32_t v = 0; return std::size_t{at} + 4 <= memory.size() ? (std::memcpy(&v, &memory[at], 4), v) : 0; };
    const auto half = [&](std::uint32_t at) { return word(at) & 0xffff; };
    std::string error;
    for (const F::TextureRecord& r : k.textures[static_cast<std::size_t>(F::TextureKind::Moby)])
        if (!F::decode_texture(k, r, textures->of[L::kMobys].emplace_back(), error)) textures->of[L::kMobys].back() = {};
    const auto start = std::chrono::steady_clock::now();
    std::vector<L::MobySource> sources;
    std::vector<std::string> out;
    L::moby_sources(k, sources, out);
    m.models = L::make_moby_models(sources, textures);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::printf("mobys: %zu classes, %zu models, %zu vertices, %zu triangles (%zu without a texture), %zu left out; made in %.1f ms\n", m.models->classes.size(), m.models->models.size(),
                m.models->mesh.objects.size(), m.models->mesh.indices.size() / 3, m.models->mesh.plain, out.size() + m.models->mesh.left_out, ms);
    check(out.empty() && m.models->mesh.left_out == 0, "every moby class is read");
    if (t.mobys == 0) return m;
    std::vector<std::uint32_t> drawn;
    for (std::uint32_t at = word(t.mobys); at + 0x100 <= memory.size() && memory[at + 0x20] != 0xff; at += 0x100)
        if (memory[at + 0x20] < 0x80 && memory[at + 0x31] != 0) drawn.push_back(at);
    std::size_t records = 0, matched = 0, known = 0, as_listed = 0;
    float most = 0, least = 1e9f;
    for (std::uint32_t r = word(t.moby_ring); records < 512 && half(r) != 0 && half(r) < 256; ++records) {
        const std::uint32_t parts = half(r), list = r + layout.light + 0x80, first = word(list) >> 8 << 4, shadow = deadlocked ? 0 : word(r + 0x14);
        for (std::uint32_t& at : drawn) {
            if (at == 0 || (deadlocked && at != word(t.mobys) + 0x100 * half(r + 2))) continue;
            const std::uint32_t cls = word(at + 0x24), table = word(cls), counts = word(cls + 4);
            const std::uint32_t high = counts & 255, low = counts >> 8 & 255, metal = counts >> 16 & 255;
            std::uint32_t packet = ~0u;
            for (std::uint32_t i = 0; table != 0 && i < 1024 && i < high + low + metal + 512; ++i)
                if (word(table + 16 * i + 8) == first) packet = i, i = 1024;
            if (packet == ~0u) continue;
            ++matched;
            const L::MobyModels::Class* c = m.models->find(half(at + layout.number));
            if (c != nullptr) {
                ++known;
                float light[8][4];
                std::memcpy(light, &memory[r + layout.light], sizeof light);
                const auto add = [&](std::int32_t model) {
                    if (model < 0) return;
                    m.objects.push_back(L::moby_object(memory, at, model, light, {}, m.joints, layout));
                    const Object& o = m.objects.back();
                    const Mesh& mesh = m.models->models[static_cast<std::size_t>(model)];
                    float far = 0;
                    for (std::uint32_t q = mesh.part[0].first; q < mesh.part[0].first + mesh.part[0].count; ++q) {
                        const Range& range = m.models->mesh.ranges[q];
                        for (std::uint32_t i = range.first_index; i < range.first_index + range.index_count; ++i) {
                            const Vec3 p = m.models->mesh.objects[m.models->mesh.indices[i]].pos;
                            const auto axis = [&](float Vec3::*a) { return o.place.ax.*a * p.x + o.place.ay.*a * p.y + o.place.az.*a * p.z + o.place.pos.*a - o.bounds.centre.*a; };
                            const float x = axis(&Vec3::x), y = axis(&Vec3::y), z = axis(&Vec3::z);
                            far = std::max(far, std::sqrt(x * x + y * y + z * z) / o.bounds.radius);
                        }
                    }
                    most = std::max(most, far), least = std::min(least, far);
                };
                if (packet == 0 && parts == high) add(c->high), ++as_listed;
                else if (packet == high && parts == low) add(c->low), ++as_listed;
                else
                    for (std::uint32_t i = 0; i < parts; ++i)
                        for (std::uint32_t p = 0; p < c->pieces.size(); ++p)
                            if (word(table + 16 * (high + low + metal + p) + 8) == word(list + 8 * i) >> 8 << 4) add(c->pieces[p]);
            }
            at = 0;
            break;
        }
        r += layout.light + 16 * ((parts >> 1) + 9) + (shadow != 0 ? (shadow >> 16) << 4 : 0);
    }
    if (deadlocked) check(matched == records && records == drawn.size(), "each moby drawn has its record");  // (RAC3's are told by their first packet, which some share)
    cull_objects(m.objects, view, m.list);
    std::printf("%zu mobys drawn by the game, %zu records, %zu of them a moby's, %zu of a class that is known, %zu a whole detail; %zu objects, %zu in view\n", drawn.size(), records, matched, known, as_listed,
                m.objects.size(), m.list.items.size());
    if (!m.objects.empty()) std::printf("their vertices, not posed, up to %.2f .. %.2f of their spheres' radius\n", least, most);
    return m;
}

struct SkyOf {
    std::shared_ptr<const L::SkyScene> scene;
    std::vector<SkyPart> parts;
};
SkyOf sky_of(const F::LevelCore& k, std::span<const std::uint8_t> memory, const MobyTables& t) {
    SkyOf s;
    F::SkyModel sky;
    std::vector<F::Texture> textures;
    std::string error;
    if (k.sky == 0) return s;
    check(F::read_sky(k.data, k.sky, k.sky, F::SkyLayout::Rac3, sky, error) && F::read_sky_textures(k.data, k.sky, textures, error, k.texels), "the sky is read");
    s.scene = L::make_sky(sky, textures);
    std::uint32_t at = 0;
    if (std::size_t{t.sky} + 4 <= memory.size()) std::memcpy(&at, &memory[t.sky], 4);
    if (t.sky != 0) s.parts = L::sky_parts(memory, at);
    std::printf("sky: %zu shells, %zu triangles (%zu left out), %zu textures; %zu parts in memory\n", s.scene->shells.size(), s.scene->indices.size() / 3, s.scene->left_out, textures.size(), s.parts.size());
    check(t.sky == 0 || s.parts.size() == s.scene->shells.size(), "as many shells in memory as on the disc");
    return s;
}

struct Particles {
    std::shared_ptr<const L::ParticleTextures> textures;
    std::vector<EffectQuad> quads;
    std::optional<L::Sea> sea;
    std::vector<SurfaceVertex> pool_vertices;
    std::vector<SurfaceBatch> pools;
};
Particles particles_of(const F::LevelCore& k, std::span<const std::uint8_t> memory, const MobyTables& t, const View& view) {
    Particles p;
    p.textures = L::particle_textures(k);
    std::size_t unknown = 0, none = 0, no_texture = 0;
    if (t.particles.pool != 0) L::read_particles(memory, t.particles, view, p.quads, unknown);
    if (L::QuadTables q = t.quads; q.textures != 0) {  // the game's records of the textures against the disc's; the round shadows, under the rest
        q.set_textures(*p.textures);
        std::size_t other = 0, used = 0;
        for (std::uint32_t i = 0; i < q.texture_count; ++i) {
            const std::uint8_t* r = memory.data() + q.textures + 16 * i;
            const auto& image = p.textures->all[q.first_texture + i];
            other += !image.px.empty() && (image.w != 1u << r[12] || image.h != 1u << r[13]);
            used += std::any_of(r, r + 8, [](std::uint8_t b) { return b != 0; });
        }
        std::vector<EffectQuad> shadows;
        L::read_shadows(memory, q, view, shadows);
        std::printf("quads: %zu of the %u textures' records are not the disc's, %zu used; %zu round shadows\n", other, q.texture_count, used, shadows.size());
        g_bad += other != 0;
        p.quads.insert(p.quads.begin(), shadows.begin(), shadows.end());
    }
    for (const auto& i : p.textures->all) none += i.px.empty();
    for (const EffectQuad& q : p.quads) no_texture += q.texture >= 0 && (static_cast<std::size_t>(q.texture) >= p.textures->all.size() || p.textures->all[static_cast<std::size_t>(q.texture)].px.empty());
    std::printf("particles: %zu textures (%zu not on the disc), %zu in the view's depths, %zu mixed in another way, %zu of no texture\n", p.textures->all.size(), none, p.quads.size(), unknown, no_texture);
    if (p.sea = L::find_sea(memory, t.sea, *p.textures); p.sea) {
        std::vector<SurfaceVertex> vertices;
        std::vector<SurfaceBatch> batches;
        L::make_sea(*p.sea, view, vertices, batches);
        std::printf("sea: at %.2f, mirrors texture %d, %zu layers, %zu triangles\n", static_cast<double>(p.sea->height), p.sea->mirrored.texture, batches.size(), vertices.size() / 3);
    }
    L::find_pools(memory, t.pools, *p.textures, view, p.pool_vertices, p.pools);
    if (t.pools.function != 0) std::printf("pools: %zu draws, %zu triangles\n", p.pools.size(), p.pool_vertices.size() / 3);
    return p;
}

int draw(L::GcLevel& g, const Mobys& mobys, const SkyOf& sky, const Particles& particles, View view, const DrawList& list, int gpu, const std::string& to) {
    gpu_test::Headless vk;
    std::string error;
    if (!vk.init(gpu, error)) return std::printf("no GPU: %s\n", error.c_str()), 1;
    std::printf("on %s\n", vk.name.c_str());
    const std::vector<rac::gpu::ShaderBlob> blobs = scene_shaders(1);
    rac::gpu::ShaderTable table;
    table.blobs = blobs.data(), table.count = static_cast<std::uint32_t>(blobs.size());
    auto dev = rac::vk::create_gpu_device(vk.c);
    if (!dev || !dev->init(table, 2, error)) return std::printf("the device: %s\n", error.c_str()), 1;
    const std::uint32_t h = 1080, w = static_cast<std::uint32_t>(std::lround(static_cast<float>(h) * view.tan_x / view.tan_y));
    rac::gpu::Image* colour = dev->make_image(rac::gpu::ImageKind::Target, w, h, 1, 1);
    rac::gpu::Image* depth = dev->make_image(rac::gpu::ImageKind::Depth, w, h, 1, 1);
    rac::gpu::Buffer* back = dev->make_buffer(rac::gpu::BufferKind::Readback, std::uint64_t{4} * w * h);
    int rc = 0;
    {
        L::LevelDrawer drawer(*dev, scene_shader_ids(1).world, 2);
        if (std::getenv("LEVEL_NO_SHINE") == nullptr) drawer.renderer().set_shine(scene_shader_ids(1).shine);
        L::MobyDrawer moby_drawer(*dev, scene_shader_ids(1).world, scene_shader_ids(1).object, 2);
        L::SkyDrawer sky_drawer(*dev, scene_shader_ids(1).sky, 2);
        L::ParticleDrawer particle_drawer(*dev, scene_shader_ids(1).effect, 2);
        L::SeaDrawer sea_drawer(*dev, scene_shader_ids(1).surface, 2);
        L::WorldFrames frames;
        for (std::uint32_t f = 1; f <= 3; ++f) {  // (the first loads)
            L::WorldFrame frame;
            frame.id = f, frame.model = g.model, frame.view = view, frame.list = list;
            frames.put(std::move(frame), g);
            auto taken = frames.take(f);
            const int slot = static_cast<int>(f & 1);
            dev->wait_slot(slot);
            dev->begin_slot(slot);
            const auto start = std::chrono::steady_clock::now();
            const bool good = taken && drawer.begin_frame(slot, taken->frame.model, taken->relit(), {}, error, taken->moved);
            if (good && !moby_drawer.begin_frame(slot, mobys.models, mobys.objects, mobys.joints, error)) std::printf("the mobys are not drawn: %s\n", error.c_str()), rc = 1;
            const bool has_sky = good && !sky.parts.empty();
            if (has_sky && !sky_drawer.begin_frame(slot, sky.scene, sky.parts, error)) std::printf("the sky is not drawn: %s\n", error.c_str()), rc = 1;
            if (good && !particle_drawer.begin_frame(slot, particles.textures, particles.quads, error)) std::printf("the particles are not drawn: %s\n", error.c_str()), rc = 1;
            if (good && !sea_drawer.begin_frame(slot, particles.textures, particles.sea ? &*particles.sea : nullptr, view, error, particles.pool_vertices, particles.pools)) std::printf("the sea is not drawn: %s\n", error.c_str()), rc = 1;
            if (!good) return std::printf("not drawn: %s\n", error.c_str()), 1;
            const float clear[4] = {view.fog_colour.x, view.fog_colour.y, view.fog_colour.z, 1}, far = 0;
            dev->begin_rendering(colour, depth, clear, &far);
            dev->set_viewport(0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1);
            dev->set_scissor({0, 0, w, h});
            const bool drew = drawer.draw(taken->frame.view, taken->frame.list, [&] { return !has_sky || sky_drawer.draw(view); }) && moby_drawer.draw(view, mobys.list) && sea_drawer.draw(view) && particle_drawer.draw(view);
            dev->end_rendering();
            dev->read_image(colour, back, 0);
            const double cpu = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            dev->submit_slot(slot);
            dev->wait_slot(slot);
            const double all = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            const auto& s = drawer.stats();
            std::printf("frame %u: %s, %u draws, %u instances, %llu triangles, %u not drawn; %.2f ms on the CPU, %.2f to the end\n", f, drew ? "drawn" : "NOT DRAWN", s.draws, s.instances,
                        static_cast<unsigned long long>(s.triangles), s.not_drawn, cpu, all);
            rc |= !drew;
        }
        std::ofstream out(to, std::ios::binary);
        out << "P6\n" << w << " " << h << "\n255\n";
        for (std::uint32_t i = 0; i < w * h; ++i) out.write(reinterpret_cast<const char*>(back->ptr) + std::size_t{4} * i, 3);
    }
    dev->wait_idle();
    dev->destroy(back), dev->destroy(colour), dev->destroy(depth);
    return rc;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 6) return 2;
    const int number = std::atoi(argv[3]);
    G::Disc disc;
    G::LevelFiles files;
    F::LevelCore k;
    std::string error;
    k.level = number;
    if (std::string(argv[1]) == "deadlocked") k.texels = F::TexelOrder::Blocks;
    if (!disc.open(argv[2], error) || !G::read_level_files(disc, number, files, error) || !G::primary_range(files, G::PrimaryRange::CoreIndex, k.index, error) ||
        !G::primary_range(files, G::PrimaryRange::GsRam, k.gs_ram, error) || !G::primary_range(files, G::PrimaryRange::CoreData, k.data, error) ||
        !F::parse_level_core(k, static_cast<std::uint32_t>(files.ranges[static_cast<int>(G::PrimaryRange::CoreData)].size), error))
        return std::printf("%s\n", error.c_str()), 1;
    const std::vector<std::uint8_t> memory = file(argv[4]);
    L::GcTables t;
    MobyTables moby_tables;
    if (memory.size() < 0x2000000 || !tables(argv[5], t, moby_tables)) return std::printf("no memory, or no tables\n"), 1;

    L::GcSource source;
    const auto own = std::make_shared<L::OwnTextures>();
    source.textures = own;
    const F::TextureKind kinds[] = {F::TextureKind::Tfrag, F::TextureKind::Tie, F::TextureKind::Shrub};
    for (std::size_t i = 0; i < 3; ++i)
        for (const F::TextureRecord& r : k.textures[static_cast<std::size_t>(kinds[i])])
            if (!F::decode_texture(k, r, source.textures->of[i].emplace_back(), error)) source.textures->of[i].back() = {};
    if (!L::names_of(k, source, error)) return std::printf("the names: %s\n", error.c_str()), 1;
    if (const char* world = std::getenv("LEVEL_WORLD")) {  // the same from the game's asset
        rac::mrpw::World w;
        L::GcSource s;
        const bool read = rac::mrpw::read_world(world, w);
        if (read) L::names_of(w, s);
        check(read && s.ties == source.ties && s.shrubs == source.shrubs && s.shrub_names == source.shrub_names && s.chunk_names == source.chunk_names, "the asset's names are the disc's");
    }
    const std::vector<std::uint8_t> gs = gs_memory(k);
    L::far_pictures(memory, gs, t, source);
    const std::size_t pictures = source.textures->of[L::kFar].size();

    // the memory's against the disc's
    const auto word = [&](std::uint32_t at) { std::uint32_t v = 0; return at + 4 <= memory.size() ? (std::memcpy(&v, &memory[at], 4), v) : 0; };
    std::size_t equal = 0, other = 0;
    for (std::uint32_t i = 0; i < word(t.tie_count) && i < k.tie_classes.size(); ++i) {
        F::TieClass a, b;
        const std::size_t o = k.tie_classes[i].offset;
        const bool ra = F::read_tie_class(memory, word(t.tie_classes + 4 * i), 0, a, error), rb = o != 0 && F::read_tie_class(k.data, o, o, b, error);
        ++(ra == rb && same(a, b) ? equal : other);
    }
    std::printf("tie classes: %zu as on the disc, %zu not (%u in memory, %zu on the disc)\n", equal, other, word(t.tie_count), k.tie_classes.size());
    check(other == 0 && equal != 0, "the ties");
    equal = other = 0;
    for (std::uint32_t i = 0; i < word(t.shrub_count) && i < k.shrub_classes.size(); ++i) {
        F::ShrubClass a, b;
        const std::size_t o = k.shrub_classes[i].offset;
        const bool ra = F::read_shrub_class(memory, word(t.shrub_classes + 4 * i), 0, a, error), rb = o != 0 && F::read_shrub_class(k.data, o, o, b, error);
        ++(ra == rb && same(a, b) ? equal : other);
    }
    std::printf("shrub classes: %zu as on the disc, %zu not (%u in memory, %zu on the disc)\n", equal, other, word(t.shrub_count), k.shrub_classes.size());
    check(other == 0 && equal != 0, "the shrubs");
    equal = other = 0;
    std::vector<F::TerrainChunk> chunks;
    if (!F::read_terrain(k.data, k.tfrags, true, chunks, error)) std::printf("the ground: %s\n", error.c_str());
    for (std::uint32_t i = 0; i < word(t.terrain_count) && i < chunks.size(); ++i) {
        F::TerrainChunk a;
        const std::uint32_t at = word(t.terrain) + 0x40 * i;
        ++(F::read_terrain_chunk(memory, at, word(at + 0x10), a, error) && same(a, chunks[i]) ? equal : other);
    }
    std::printf("chunks: %zu as on the disc, %zu not\n", equal, other);
    check(other == 0 && equal != 0, "the ground");

    const auto start = std::chrono::steady_clock::now();
    L::GcLevel g;
    if (!g.load(memory, t, std::move(source), error)) return std::printf("not loaded: %s\n", error.c_str()), 1;
    const auto loaded = std::chrono::steady_clock::now();
    const std::uint32_t lit = g.read_lit(memory, t);
    const auto lighted = std::chrono::steady_clock::now();
    g.refresh(memory, t);
    const auto fresh = std::chrono::steady_clock::now();
    g.colours.update(memory);
    const auto updated = std::chrono::steady_clock::now();
    const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    const L::LevelModel& m = *g.model;
    std::printf("%zu classes, %zu instances, %zu + %zu vertices, %zu indices, %zu colours, %zu texture arrays, %zu far pictures, %zu left out, %zu triangles without a texture\n", g.classes.size(),
                g.instances.size(), m.mesh.vertices.size(), m.mesh.terrain.size(), m.mesh.indices.size(), m.colours.size(), m.mesh.arrays.size(), pictures, g.left_out.size(), m.mesh.left_out);
    std::printf("loaded in %.1f ms; a frame: the records %.3f ms, the ties' light %.3f (%u lit), the other colours %.3f\n", ms(start, loaded), ms(lighted, fresh), ms(loaded, lighted), lit, ms(fresh, updated));
    for (const std::string& s : g.left_out) std::printf("left out: %s\n", s.c_str());
    check(g.left_out.empty(), "every class is read");
    check(!g.is_other(memory, t), "the level is the one loaded");
    bool numbers = true;
    for (std::uint32_t c = 0, i = 0; c < word(t.tie_count); ++c) {
        const std::uint32_t cls = word(t.tie_classes + 4 * c), first = t.tie_instances != 0 ? word(t.tie_instances) + 0x20 * word(cls + 0x20) : word(cls + 0x20);
        for (std::uint32_t n = 0; n < g.classes[c].instance_count; ++n, ++i) numbers = numbers && g.tie_at(first + 0x20 * n) == static_cast<std::int32_t>(i);
    }
    check(numbers, "a tie's record gives its number");
    {  // a tie the game moves: told once, kept for who missed it
        std::vector<std::uint8_t> other = memory;
        L::GcLevel copy = g;  // (what it takes is the drawing's)
        const std::uint32_t tie = 0;
        const std::uint32_t cls = word(t.tie_classes + 4 * copy.tie_class_of(tie)), record = t.tie_instances != 0 ? word(t.tie_instances) + 0x20 * word(cls + 0x20) : word(cls + 0x20);
        std::uint16_t place;
        std::memcpy(&place, &memory[record + 0x12], 2);
        const float x = 1234;
        std::memcpy(&other[word(t.tie_places) + 0x40u * place + 0x30], &x, 4);
        bool good = copy.take_moved().empty();
        copy.refresh(other, t);
        L::WorldFrames frames;
        for (std::uint32_t f = 1; f <= 2; ++f) {
            L::WorldFrame frame;
            frame.id = f;
            frames.put(std::move(frame), copy);
        }
        const auto taken = frames.take(2);  // (the first was not drawn)
        good = good && taken && taken->moved.size() == 1 && taken->moved[0].instance == tie && taken->moved[0].at.pos.x == x && copy.world().placements[tie].pos.x == x;
        copy.refresh(memory, t);
        good = good && copy.take_moved().size() == 1 && copy.all_moved().size() == 1 && copy.world().placements[tie].pos.x == copy.model->placements[tie].pos.x;
        check(good && copy.take_moved().empty(), "a tie the game moves");
    }
    std::printf("what the ties mirror: %zu ranges, %zu triangles, %zu packets whose picture moves (%zu of them not, for want of a matrix)\n", m.mesh.shine_ranges.size(), m.mesh.shine_indices.size() / 3, m.mesh.moving, m.mesh.still);
    reaches(g, m);
    boxes(g, m);

    View view = L::read_view(memory, t, g);
    std::printf("eye %.1f %.1f %.1f, tangents %.3f %.3f, near %.4f, fog %.1f .. %.1f clear %.2f .. %.2f\n", view.eye.x, view.eye.y, view.eye.z, view.tan_x, view.tan_y, view.near_z, view.fog_near,
                view.fog_far, view.fog_near_clear, view.fog_far_clear);
    if (const char* wide = std::getenv("LEVEL_WIDE")) view.tan_x = view.tan_y * static_cast<float>(std::atof(wide));  // the picture's shape
    if (const char* lod = std::getenv("LEVEL_LOD")) view.lod_distance = static_cast<float>(std::atof(lod));  // how far the details reach
    DrawList list;
    cull_world(g.world(), view, list);
    // what the game lit it was about to draw
    std::vector<bool> taken(g.instances.size());
    for (const Item& i : list.items) taken[i.instance] = true;
    std::size_t missed = 0;
    for (std::uint32_t i = 0; i < g.instances.size(); ++i) {
        const bool tie = std::any_of(g.classes.begin(), g.classes.end(), [&](const WorldClass& c) { return c.kind == WorldKind::Tie && i >= c.first_instance && i < c.first_instance + c.instance_count; });
        if (!tie || taken[i] || !(g.colours.lit(i, 0) || g.colours.lit(i, 1) || g.colours.lit(i, 2))) continue;
        if (++missed <= 10) std::printf("tie %u of class %u: lit by the game, not in view here\n", i, g.tie_class_of(i));
    }
    std::printf("%zu ties lit by the game and not in view here\n", missed);
    // (a game that keeps what it lit leaves here only what this frame lit: LEVEL_UNLIT=1 draws the rest too, in the colours of no light)
    const std::size_t all = list.items.size(), left = std::getenv("LEVEL_UNLIT") != nullptr ? 0 : g.leave_unlit(list);
    std::printf("%zu things in view, %zu ties of them never lit\n", all, left);
    check(all != 0, "something is in view");
    const Mobys mobys = mobys_of(k, memory, moby_tables, own, view);
    if (argc >= 8) g_bad += draw(g, mobys, sky_of(k, memory, moby_tables), particles_of(k, memory, moby_tables, view), view, list, std::atoi(argv[6]), argv[7]);
    std::printf(g_bad == 0 ? "good\n" : "BAD\n");
    return g_bad != 0;
}

namespace {
std::vector<std::uint8_t> gs_memory(const F::LevelCore& k) {
    // (32-bit pixels and 8-bit ones are the same bytes of a block in another order: both written in the replica's)
    std::vector<std::uint8_t> gs(4u << 20);
    static constexpr std::uint8_t kColumn[2][4][16] = {{{0, 4, 16, 20, 32, 36, 48, 52, 2, 6, 18, 22, 34, 38, 50, 54},
                                                        {8, 12, 24, 28, 40, 44, 56, 60, 10, 14, 26, 30, 42, 46, 58, 62},
                                                        {33, 37, 49, 53, 1, 5, 17, 21, 35, 39, 51, 55, 3, 7, 19, 23},
                                                        {41, 45, 57, 61, 9, 13, 25, 29, 43, 47, 59, 63, 11, 15, 27, 31}},
                                                       {{32, 36, 48, 52, 0, 4, 16, 20, 34, 38, 50, 54, 2, 6, 18, 22},
                                                        {40, 44, 56, 60, 8, 12, 24, 28, 42, 46, 58, 62, 10, 14, 26, 30},
                                                        {1, 5, 17, 21, 33, 37, 49, 53, 3, 7, 19, 23, 35, 39, 51, 55},
                                                        {9, 13, 25, 29, 41, 45, 57, 61, 11, 15, 27, 31, 43, 47, 59, 63}}};
    const auto weave = [](std::uint32_t x, std::uint32_t y) { return (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3; };
    for (const F::GsRamEntry& e : k.gs_ram_table) {
        const std::size_t size = std::size_t{e.width} * e.height * (e.psm == 0 ? 4 : 1);
        if ((e.psm != 0 && e.psm != 0x13) || e.offset + size > k.gs_ram.size()) continue;
        for (std::uint32_t y = 0; y < e.height; ++y)
            for (std::uint32_t x = 0; x < e.width; ++x) {
                const std::uint8_t* from = k.gs_ram.data() + e.offset;
                if (e.psm == 0) {
                    const std::uint32_t page = x / 64 + y / 32 * std::max(e.width / 64u, 1u), in = (y % 8 / 2) * 16 + (x % 8 / 2) * 4 + (y & 1) * 2 + (x & 1);
                    std::memcpy(&gs[(e.dest * 256 + page * 8192 + weave(x % 64 / 8, y % 32 / 8) * 256 + in * 4) & (gs.size() - 4)], from + 4 * (std::size_t{y} * e.width + x), 4);
                } else {
                    const std::uint32_t page = x / 128 + y / 64 * std::max(e.width / 128u, 1u), column = y % 16 / 4;
                    gs[(e.dest * 256 + page * 8192 + weave(x % 128 / 16, y % 64 / 16) * 256 + column * 64 + kColumn[column & 1][y % 4][x % 16]) & (gs.size() - 1)] = from[std::size_t{y} * e.width + x];
                }
            }
    }
    return gs;
}
}  // namespace
