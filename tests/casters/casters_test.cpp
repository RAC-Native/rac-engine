// What casts into the sun's maps, whether the view takes it or not (tests/casters/CMakeLists.txt).
#include <rac/level/casters.h>
#include <rac/level/gc_casters.h>
#include <rac/scene/cast.h>
#include <rac/scene/own_shadows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace {
using namespace rac;
using scene::Vec3;

int g_bad = 0;
void check(bool good, const std::string& what) {
    if (!good) ++g_bad, std::printf("FAILED: %s\n", what.c_str());
}

// The eye at 0 looking along y, the sun high on the right
scene::View view() {
    scene::View v;
    v.right = {1, 0, 0}, v.up = {0, 0, 1}, v.forward = {0, 1, 0}, v.tan_x = 1, v.tan_y = 0.75f;
    return v;
}
look::CascadeFit fitted(bool keep = false) {
    look::CascadeView v;
    v.up = {0, 0, 1}, v.ahead = {0, 1, 0};
    look::CascadeFit fit;
    look::CascadeOptions o;
    o.keep = keep;
    fit.fit(v, {0.6f, 0, 0.8f}, o);
    return fit;
}
scene::MapReach reach(const look::Cascade& c) { return {c.texels, look::kCascadeSplits[look::kCascades - 1]}; }

// A cascade as the scene's box: the same things in it, the same place in the map
void boxes() {
    const look::CascadeFit fit = fitted(true);
    std::mt19937 random(7);
    std::uniform_real_distribution<float> at(-500, 500), size(0.1f, 60);
    int in = 0, other = 0;
    float most = 0;
    for (int k = 0; k < look::kCascades; ++k) {
        const scene::CastView map = look::cast_view(fit.at[k]);
        const scene::ViewPush push = scene::cast_push(map, scene::View{});
        for (int i = 0; i < 4000; ++i) {
            const scene::Sphere s{{at(random), at(random), at(random)}, size(random)};
            in += fit.casts(k, s);
            other += fit.casts(k, s) != scene::casts(map, s);
            const auto clip = [&](const float* m, int r) { return m[r] * s.centre.x + m[4 + r] * s.centre.y + m[8 + r] * s.centre.z + m[12 + r]; };
            for (int r = 0; r < 2; ++r) most = std::max(most, std::fabs(clip(fit.at[k].clip.m, r) - clip(push.clip, r)) * fit.at[k].side / static_cast<float>(fit.at[k].side + 500));
        }
    }
    check(in > 1000 && other <= 2, "cast_view: the cascade's own casters");
    check(most < 1e-4f, "cast_view: where the cascade's matrix puts things");
}

void kept() {
    const look::CascadeFit fit = fitted();
    const scene::View v = view();
    const scene::CastView map = look::cast_view(fit.at[2]);
    struct Thing {
        scene::Sphere s;
        bool left;
        const char* what;
    };
    const Thing things[] = {{{{0, 100, 0}, 5}, true, "a thing in the view"},          {{{250, 100, 0}, 5}, true, "one on the sun's side of it"},
                            {{{-250, 100, 0}, 5}, false, "one on the other side"},    {{{0, -100, 0}, 5}, false, "one behind the eye"},
                            {{{0, 100, 200}, 5}, true, "one high above"},             {{{0, 100, -200}, 5}, false, "one under it"},
                            {{{0, 100, 0}, 0.1f}, false, "one too small for the map"}, {{{0, 0, 0}, 600}, false, "a sky round it all"}};
    std::vector<scene::WorldInstance> all;
    std::vector<scene::Object> objects;
    scene::DrawList list;
    scene::ObjectList object_list;
    for (const Thing& t : things) {
        all.emplace_back().bounds = t.s, objects.emplace_back().bounds = t.s;
        list.items.push_back({static_cast<std::uint32_t>(all.size() - 1), 0.0f, 1.0f});
        object_list.items.push_back(static_cast<std::uint32_t>(all.size() - 1));
    }
    using scene::Part;
    list.groups = {{0, Part::Detail0, false, 0, 4}, {1, Part::Detail0, false, 4, 2}, {2, Part::Detail0, false, 6, 2}};
    object_list.groups.resize(1);
    object_list.groups[0].first = 0, object_list.groups[0].count = 8;
    scene::keep_casters(list, all, v, map, reach(fit.at[2]));
    scene::keep_casters(object_list, objects, v, map, reach(fit.at[2]));
    for (std::uint32_t i = 0; i < all.size(); ++i) {
        const bool there = std::any_of(list.items.begin(), list.items.end(), [&](const scene::Item& it) { return it.instance == i; });
        check(there == things[i].left, std::string(things[i].what) + (things[i].left ? " is drawn in the far map" : " is not"));
        check(there == (std::count(object_list.items.begin(), object_list.items.end(), i) != 0), "an object as the level's things");
    }
    check(list.visible == 3 && list.groups.size() == 2 && list.groups[0].count == 2 && list.groups[1].first == 2 && list.groups[1].count == 1, "and the groups follow");
    check(object_list.groups.size() == 1 && object_list.groups[0].count == 3, "the objects' too");

    // hidden one by one: neither shown nor casting, whatever the zones
    std::vector<scene::WorldClass> classes(1);
    classes[0].instance_count = 2, classes[0].max_distance = 1000;
    std::vector<scene::WorldInstance> two(2);
    for (auto& i : two) i.bounds = {{0, 50, 0}, 5}, i.distance = 1000;
    two[0].zone_groups = 0;
    const scene::WorldLevel level{classes, two, {}, {}, 0};
    scene::cull_world(level, v, list);
    check(list.items.size() == 1 && list.items[0].instance == 1, "a hidden thing is not drawn");
    scene::cull_casters(level, v, map, list);
    check(list.items.size() == 1 && list.items[0].instance == 1, "and does not cast");

    const auto seen = [&](const Vec3& at) { return scene::wholly_seen(v, {at, 2}); };
    check(seen({0, 50, 0}) && !seen({49, 50, 0}) && !seen({0, 50, -36}) && !seen({0, 1, 0}) && !seen({0, -50, 0}), "across the view's edge is not wholly seen");
}

void own_shadows() {
    scene::OwnShadows own(3);
    check(!own.hidden(), "the game's shadows until the sun's are drawn");
    own.drawn(true);
    check(own.hidden() && own.hidden() && own.hidden() && !own.hidden(), "hidden for as long as the drawing said, then back by themselves");
    own.drawn(true), own.hidden(), own.drawn(true);
    check(own.hidden() && own.hidden() && own.hidden(), "every frame says it anew");
    own.drawn(true), own.drawn(false);
    check(!own.hidden(), "a frame without the sun's: back at once");
}

// ---- the models ----
formats::Texture texture(std::uint32_t left, std::uint32_t right) {  // (half and half, by alpha)
    formats::Texture t;
    t.width = t.height = 8;
    t.palette.fill(0x00808080u), t.palette[0] = right << 24 | 0x808080u, t.palette[1] = left << 24 | 0x808080u;
    auto& texels = t.mips.emplace_back(64, std::uint8_t{0});
    for (std::size_t i = 0; i < 64; ++i) texels[i] = i % 8 < 4;
    return t;
}
struct Level {
    level::LevelModel m;
    std::shared_ptr<level::OwnTextures> own = std::make_shared<level::OwnTextures>();
    Level() {
        m.colours.assign(1, 0xa0808080u);
        m.mesh.arrays.push_back({8, 8, {{level::kKinds, 0}}});
        m.mesh.textures.push_back({});
        m.textures = own;
    }
    // A square of the ground's plane, or upright
    void square(scene::WorldKind kind, scene::Surface surface, bool upright, std::uint16_t tex) {
        const auto base = static_cast<std::uint32_t>(m.mesh.vertices.size());
        for (int i = 0; i < 4; ++i) {
            scene::Vertex v;
            const float a = i & 1 ? 6.0f : 0.0f, b = i & 2 ? 6.0f : 0.0f;
            v.pos = upright ? Vec3{a, 0, b} : Vec3{a, b, 0};
            v.colours = scene::vertex_colour(0);
            m.mesh.vertices.push_back(v);
        }
        scene::Range r;
        r.first_index = static_cast<std::uint32_t>(m.mesh.indices.size()), r.index_count = 6, r.surface = surface, r.texture = tex;
        for (const std::uint32_t i : {0, 1, 3, 0, 3, 2}) m.mesh.indices.push_back(base + i);
        scene::WorldClass c;
        c.kind = kind, c.first_instance = static_cast<std::uint32_t>(m.instances.size()), c.instance_count = 1, c.mesh = static_cast<std::uint32_t>(m.meshes.size());
        scene::Mesh mesh;
        for (auto& part : mesh.part) part = {static_cast<std::uint32_t>(m.mesh.ranges.size()), 1};
        m.mesh.ranges.push_back(r), m.meshes.push_back(mesh), m.classes.push_back(c);
        m.instances.emplace_back(), m.placements.emplace_back();
    }
    std::uint16_t cut(std::uint32_t alpha) {  // a texture half `alpha`, half empty
        own->of[level::kTies].push_back(texture(alpha, 0));
        m.mesh.textures.push_back({static_cast<std::uint32_t>(m.mesh.arrays.size()), 3});
        m.mesh.arrays.push_back({8, 8, {{level::kTies, static_cast<std::uint32_t>(own->of[level::kTies].size() - 1)}}});
        return static_cast<std::uint16_t>(m.mesh.textures.size() - 1);
    }
};
void light() {
    using scene::WorldKind;
    struct Kind {
        const char* name;
        WorldKind kind;
        std::uint32_t alpha;
        bool upright, glows, casts;
    };
    for (const Kind& k : {Kind{"a grate", WorldKind::Tie, 0x80, false, false, true}, Kind{"leaves", WorldKind::Shrub, 0x80, true, false, true}, Kind{"glass", WorldKind::Tie, 0x50, false, false, false},
                          Kind{"a beam", WorldKind::Shrub, 0x50, true, false, false}, Kind{"a hologram", WorldKind::Tie, 0x80, false, true, false}, Kind{"a mark", WorldKind::Shrub, 0x80, false, false, false}}) {
        Level l;
        l.square(k.kind, scene::Surface::Cutout, k.upright, l.cut(k.alpha));
        l.square(k.kind, scene::Surface::Opaque, k.upright, 0);
        const std::size_t out = level::leave_out_light(l.m, [&](std::uint32_t, std::uint32_t) { return k.glows; });
        check(out == (k.casts ? 0u : 2u), std::string(k.name) + (k.casts ? " casts" : " does not cast"));
        check((l.m.mesh.ranges[0].surface == scene::Surface::Cutout) == k.casts && l.m.mesh.ranges[1].index_count == 6, "and the solid stays");
    }
}
void merged() {
    Level l;
    const std::uint16_t cut = l.cut(0x80), unread = l.cut(0x80);
    (void)unread;
    l.square(scene::WorldKind::Tie, scene::Surface::Opaque, false, 0);
    l.square(scene::WorldKind::Tie, scene::Surface::Cutout, true, cut);
    // (the first in three ranges: two solid, one cut out)
    const auto first = static_cast<std::uint32_t>(l.m.mesh.ranges.size());
    scene::Range a = l.m.mesh.ranges[0], b = a, c = l.m.mesh.ranges[1];
    a.index_count = 3, b.first_index += 3, b.index_count = 3, b.texture = cut;
    for (const scene::Range& r : {a, b, c}) l.m.mesh.ranges.push_back(r);
    for (auto& part : l.m.meshes[0].part) part = {first, 3};
    const auto points = [&](const scene::Mesh& mesh) {  // where the corners of its triangles are, in their order
        std::vector<float> all;
        for (std::uint32_t r = mesh.part[0].first; r < mesh.part[0].first + mesh.part[0].count; ++r) {
            const scene::Range& range = l.m.mesh.ranges[r];
            for (std::uint32_t i = 0; i < range.index_count; ++i) {
                const Vec3& p = l.m.mesh.vertices[l.m.mesh.indices[range.first_index + i] + static_cast<std::uint32_t>(range.vertex_base)].pos;
                all.insert(all.end(), {p.x, p.y, p.z});
            }
        }
        return all;
    };
    const auto before = points(l.m.meshes[0]);
    const level::Merged n = level::merge_solid(l.m);
    check(n.before == 4 && n.after == 3 && l.m.meshes[0].part[0].count == 2, "a thing's solid ranges are one");
    check(points(l.m.meshes[0]) == before, "with the same triangles");
    check(n.layers_before == 3 && n.layers_after == 1, "and the textures nothing reads are left out");
}

// ---- the mobys ----
struct Memory {
    std::vector<std::uint8_t> ram = std::vector<std::uint8_t>(0x4000);
    std::uint32_t count = 0;
    static constexpr std::uint32_t kFirst = 0x1000;
    template <class T> void set(std::uint32_t moby, std::uint32_t at, const T& v) { std::memcpy(&ram[moby + at], &v, sizeof v); }
    std::uint32_t moby(const Vec3& at, std::uint16_t number, std::uint32_t cls) {
        const std::uint32_t m = kFirst + 0x100 * count++;
        const float sphere[4] = {at.x * 1024, at.y * 1024, at.z * 1024, 2 * 1024}, place[4] = {at.x, at.y, at.z, 1};
        set(m, 0, sphere), set(m, 0x10, place), set(m, 0x2c, 1.0f);
        const float axes[12] = {1024, 0, 0, 0, 0, 1024, 0, 0, 0, 0, 1024, 0};
        set(m, 0xc0, axes);
        set(m, 0x20, std::int8_t{1}), set(m, 0x23, std::uint8_t{0x80}), set(m, 0x24, cls), set(m, 0x32, std::int16_t{64}), set(m, 0x36, std::uint8_t{1});
        set(m, 0x62, std::uint8_t{30}), set(m, 0xaa, number);
        set(m + 0x100, 0x20, std::int8_t{-1});
        return m;
    }
};
void mobys() {
    auto models = std::make_shared<level::MobyModels>();
    level::MobyModels::Class rigid, posed;
    rigid.high = 0, rigid.low = 1, posed.high = 2, posed.joints = 2;
    models->classes = {{7, rigid}, {8, posed}};
    level::GcMobyCasters casters;
    casters.load(models);
    Memory mem;
    const std::uint32_t ahead = mem.moby({0, 20, 0}, 7, 0x100), edge = mem.moby({19, 20, 0}, 7, 0x100), behind = mem.moby({0, -20, 0}, 7, 0x100), away = mem.moby({0, -60, 0}, 7, 0x100);
    const std::uint32_t beyond = mem.moby({0, -900, 0}, 7, 0x100), hidden = mem.moby({0, -20, 0}, 7, 0x100), faded = mem.moby({0, -20, 0}, 7, 0x100), gone = mem.moby({0, -20, 0}, 7, 0x100);
    const std::uint32_t broken = mem.moby({0, -20, 0}, 7, 0x100), unknown = mem.moby({0, -20, 0}, 9, 0x100), stands = mem.moby({5, -20, 0}, 8, 0x200), twin = mem.moby({9, -20, 0}, 8, 0x200);
    mem.set(hidden, 0x34, std::uint16_t{1}), mem.set(faded, 0x23, std::uint8_t{0x20}), mem.set(gone, 0x20, std::int8_t{-2}), mem.set(broken, 0x7c, std::int16_t{-1});
    const scene::View v = view();
    level::MobyRules rules;
    const auto put = [&](std::initializer_list<std::uint32_t> drawn) {
        for (const std::uint32_t m : drawn) casters.drawn(m);
        level::CastFrame f;
        casters.put(mem.ram, Memory::kFirst, v, rules, f);
        return f;
    };
    const auto find = [](const level::CastFrame& f, std::uint32_t m) {
        const auto at = std::find_if(f.mobys.begin(), f.mobys.end(), [&](const scene::Object& o) { return o.key == m; });
        return at != f.mobys.end() ? &*at : nullptr;
    };
    check(put({}).mobys.empty(), "nothing before a frame is begun");
    casters.begin();
    auto f = put({ahead, edge});
    check(f.moby_models == models && !find(f, ahead) && find(f, edge), "a drawn moby casts from the game's draws, unless the view's edge cuts it");
    check(find(f, behind) && find(f, behind)->model == 0 && find(f, away) && find(f, away)->model == 1, "what the view does not take casts, far away in its simpler mesh");
    for (const std::uint32_t m : {beyond, hidden, faded, gone, broken, unknown}) check(!find(f, m), "what is too far, hidden, faded, gone, in pieces or of no class does not");
    check(!find(f, stands), "nor what moves, before a pose of its class is known");
    rules.clipped = false;
    casters.begin();
    check(!find(put({ahead, edge}), edge), "a game that draws them whole keeps those too");

    std::vector<float> pose(32);
    pose[28] = 3;  // (the second joint's place)
    casters.begin();
    casters.drawn(stands), casters.posed(stands, 0x200, pose);
    f = put({});
    check(!find(f, stands) && find(f, twin) && find(f, twin)->joint_count == 2 && f.joints[find(f, twin)->first_joint + 1].pos.x == 3, "one never drawn stands as another of its class");
    casters.begin();
    f = put({});
    check(find(f, stands) && find(f, stands)->joint_count == 2, "one no longer drawn keeps its last pose");
    rules.wears = [](std::uint32_t cls, std::uint32_t own) { return cls == 0x200 ? 7u : own; };
    casters.begin();
    f = put({});
    check(find(f, stands) && find(f, stands)->model == 0 && find(f, stands)->joint_count == 0, "one in another class's model casts that one");
    rules.wears = nullptr;
    mem.set(stands, 0x24, std::uint32_t{0x300});
    casters.begin();
    check(!find(put({}), stands), "but not when its record is another thing's");
    mem.set(stands, 0x20, std::int8_t{-1});
    casters.begin();
    check(!find(put({}), twin), "the list ends where it says");
    rules.all = true;
    casters.begin();
    check(find(put({ahead}), ahead), "all of them, asked so");
    casters.load(nullptr);
    casters.begin();
    check(!casters.noting() && put({}).mobys.empty(), "no models, nothing");
}

// ---- the frames ----
void frames() {
    level::CastFrames frames;
    level::GcLevel gc;
    const auto model = std::make_shared<level::LevelModel>();
    const auto put = [&](std::uint32_t id) {
        level::CastFrame f;
        f.id = id, f.instances.resize(id);
        level::WorldFrame w;
        w.model = model;
        frames.put(std::move(f), std::move(w), gc);
    };
    std::optional<level::WorldFrames::Taken> world;
    level::CastFrame out;
    put(1), put(2), put(3);
    check(frames.take(2, world, out) && out.id == 2 && out.instances.size() == 2 && world->frame.id == 2, "a frame by its number");
    check(!frames.take(1, world, out) && !world, "not one before it");
    check(frames.take(3, world, out) && out.instances.size() == 3, "the next");
    put(4), frames.clear();
    check(!frames.take(4, world, out), "nothing of another level");
    check(!frames.wanted() && !frames.ready(model.get()) && !frames.ready(nullptr), "nobody draws from here yet");
}
}  // namespace

int main() {
    boxes();
    kept();
    own_shadows();
    light();
    merged();
    mobys();
    frames();
    std::printf(g_bad == 0 ? "casters: all checks passed\n" : "casters: %d failed\n", g_bad);
    return g_bad != 0;
}
