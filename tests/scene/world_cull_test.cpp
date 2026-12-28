// tests/scene/world_cull_test.cpp: rac/scene/world_cull.h on made-up levels. run.sh builds and runs it.
#include <rac/scene/world_cull.h>
#include <rac/scene/view_push.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <set>
#include <vector>

using namespace rac::scene;

namespace {
int g_bad = 0;
void check(bool ok, const char* what) {
    if (!ok) ++g_bad, std::printf("FAIL %s\n", what);
}

struct Level {
    std::vector<WorldClass> classes;
    std::vector<WorldInstance> instances;
    std::vector<Placement> placements;
    std::vector<Box> boxes;
    WorldLevel view() const { return {classes, instances, placements, boxes, 1}; }
    WorldClass& add_class(WorldKind k, float half) {
        WorldClass c;
        c.kind = k;
        c.first_instance = static_cast<std::uint32_t>(instances.size());
        c.lod[0] = 20, c.lod[1] = 40, c.lod[2] = 80;
        for (int i = 0; i < 8; ++i) c.box.corner[i] = {(i & 1) ? half : -half, (i & 2) ? half : -half, (i & 4) ? half : -half};
        return classes.emplace_back(c);
    }
    WorldInstance& add(Vec3 at, float half, float distance) {
        ++classes.back().instance_count;
        Placement p;
        p.pos = at;
        placements.push_back(p);
        WorldInstance in;
        in.bounds = {at, half * std::sqrt(3.0f)};
        in.distance = distance;
        return instances.emplace_back(in);
    }
};
const Item* find(const DrawList& l, std::uint32_t inst, Part p) {
    for (const Group& g : l.groups)
        for (std::uint32_t i = g.first; i < g.first + g.count; ++i)
            if (g.part == p && l.items[i].instance == inst) return &l.items[i];
    return nullptr;
}
bool near(float a, float b) { return std::fabs(a - b) < 1e-5f; }

void details() {
    Level L;
    L.add_class(WorldKind::Tie, 0.5f);
    for (float z : {10.0f, 30.0f, 60.0f, 90.0f, 101.0f, -5.0f}) L.add({0, 0, z}, 0.5f, 100);
    View v;
    DrawList d;
    cull_world(L.view(), v, d);
    check(d.tested == 6 && d.visible == 4, "ties: four of six drawn");
    const Item* a = find(d, 0, Part::Detail0);
    const Item* b = find(d, 1, Part::Detail0);
    const Item* c = find(d, 2, Part::Detail1);
    check(a && a->morph == 0 && b && near(b->morph, 0.5f) && c && near(c->morph, 0.5f) && find(d, 3, Part::Detail2), "ties: details and morphs");
    v.draw_distance = 0;
    v.lod_distance = 0;
    cull_world(L.view(), v, d);
    check(d.visible == 5 && find(d, 4, Part::Detail0) && find(d, 3, Part::Detail0), "no limit: all in front, full detail");
    L.classes[0].hidden = true;
    cull_world(L.view(), v, d);
    check(d.items.empty() && d.groups.empty(), "a hidden class");
}

void shrubs() {
    Level L;
    L.add_class(WorldKind::Shrub, 0.5f);
    L.add({0, 0, 50}, 0.5f, 100);
    L.add({0, 0, 96}, 0.5f, 100);
    L.add_class(WorldKind::Shrub, 0.5f).has_far = true;
    for (float z : {20.0f, 32.0f, 50.0f, 92.0f}) L.add({0, 0, z}, 0.5f, 100).far_switch = 30;
    View v;
    DrawList d;
    cull_world(L.view(), v, d);
    check(find(d, 0, Part::Detail0)->alpha == 1 && near(find(d, 1, Part::Detail0)->alpha, 0.5f), "shrubs: the fade at the distance's end");
    check(find(d, 2, Part::Detail0) && !find(d, 2, Part::Far), "shrubs: near, no stand-in");
    const Item *n = find(d, 3, Part::Detail0), *f = find(d, 3, Part::Far);
    check(n && f && near(n->alpha, 0.75f) && near(f->alpha, 0.25f), "shrubs: both while one replaces the other");
    check(!find(d, 4, Part::Detail0) && find(d, 4, Part::Far)->alpha == 1 && near(find(d, 5, Part::Far)->alpha, 0.5f), "shrubs: the stand-in alone, its fade");
    bool faded = false, order = true;
    for (const Group& g : d.groups) order &= !(faded && !g.faded), faded |= g.faded;
    check(faded && order, "the faded groups after the opaque ones");
}

void terrain() {
    Level L;
    L.add_class(WorldKind::Terrain, 0);
    const float zs[] = {10, 20, 30, 40, 60, 80, 90, 101, 60, 103};
    for (float z : zs) {
        L.add({0, 0, z}, 1.0f, 100);
        Box b;
        for (int i = 0; i < 8; ++i) b.corner[i] = {(i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : -1.0f, z + ((i & 4) ? 1.0f : -1.0f)};
        L.boxes.push_back(b);
    }
    L.instances[8].far_switch = 1;
    View v;
    DrawList d;
    cull_world(L.view(), v, d);
    const auto is = [&](std::uint32_t i, Part p, float m) { const Item* x = find(d, i, p); return x != nullptr && x->morph == m; };
    check(d.visible == 9 && is(0, Part::Detail0, 0) && is(1, Part::Detail0, 1) && is(2, Part::Detail0, 1), "terrain: near");
    check(is(3, Part::Detail0, 1) && is(4, Part::Detail1, 1) && is(5, Part::Detail1, 1) && is(6, Part::Detail2, 0), "terrain: middle, far");
    check(is(7, Part::Detail2, 0) && is(8, Part::Detail2, 0) && !find(d, 9, Part::Detail2), "terrain: the last still reaching in, one always far, one gone");
    // the one always far, a corner of its box behind the eye, then far beside the picture: detail 0; beside it by less: detail 2 again
    Box& cut = L.boxes[8];
    const auto far_one = [&](Vec3 centre, float radius, Vec3 corner) {
        const Box was = cut;
        const Sphere at = L.instances[8].bounds;
        L.instances[8].bounds = {centre, radius}, cut.corner[0] = corner;
        cull_world(L.view(), v, d);
        cut = was, L.instances[8].bounds = at;
    };
    far_one({0, 0, 60}, 70, {0, 0, -1});
    check(is(8, Part::Detail0, 1) && find(d, 8, Part::Detail0)->nearest == -1 && !find(d, 8, Part::Detail2), "terrain: one always far that the near plane cuts is drawn whole");
    far_one({0, 0, 60}, 70, {4.1f * 10 * v.tan_x, 0, 10});
    check(is(8, Part::Detail0, 1) && find(d, 8, Part::Detail0)->nearest == 10, "terrain: a side alone changes detail without a near cut");
    far_one({0, 0, 60}, 70, {3.9f * 10 * v.tan_x, 0, 10});
    check(is(8, Part::Detail2, 0), "terrain: not one that only leaves the picture");
    // a chunk whose sphere reaches into the picture, its box beside it
    v.eye = {3, 0, 9.5f};
    v.tan_x = 0.3f;
    L.instances[0].bounds.radius = 6;
    cull_world(L.view(), v, d);
    check(!find(d, 0, Part::Detail0), "terrain: its own box decides at the edge");
}

void zones_and_views() {
    Level L;
    L.add_class(WorldKind::Tie, 0.5f);
    L.add({0, 0, 10}, 0.5f, 100).zone = 0;
    L.add({0, 0, 12}, 0.5f, 100).zone = 1;
    L.instances[1].zone_groups = 2;
    L.add({0, 0, 14}, 0.5f, 100).zone = 9;
    L.add({-17, 0, 10}, 0.5f, 100);
    const std::uint8_t zones[2] = {1, 1};
    View v[2];
    v[0].zones = zones;
    v[1].tan_x = 32.0f / 9.0f * 0.5f;
    DrawList d[2];
    for (int i = 0; i < 2; ++i) cull_world(L.view(), v[i], d[i]);
    check(d[0].visible == 1 && find(d[0], 0, Part::Detail0), "zones: the seen group alone, a zone past the table not");
    check(d[1].visible == 4, "32:9: what stands at the side is drawn");
    const ListDiff c = compare(d[1], d[0]);
    check(c.same == 1 && c.missing == 3 && c.extra == 0 && c.other_detail == 0, "compare: one the same, three missing");
}

// Against a decision made another way: points all over each box; an instance with a point in the picture must be drawn
void random_levels() {
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> at(-150, 150), ang(-3.14159f, 3.14159f), u(-1, 1);
    Level L;
    L.add_class(WorldKind::Tie, 3.0f);
    for (int i = 0; i < 4000; ++i) {
        L.add({at(rng), at(rng), at(rng)}, 3.0f, 120);
        const float a = ang(rng), c = std::cos(a), s = std::sin(a);
        L.placements.back().ax = {c, s, 0};
        L.placements.back().ay = {-s, c, 0};
    }
    std::uint64_t drawn = 0, needed = 0;
    for (int k = 0; k < 40; ++k) {
        View v;
        const float a = ang(rng), b = ang(rng) * 0.4f;
        v.forward = {std::cos(a) * std::cos(b), std::sin(a) * std::cos(b), std::sin(b)};
        v.right = {std::sin(a), -std::cos(a), 0};
        v.up = {-std::cos(a) * std::sin(b), -std::sin(a) * std::sin(b), std::cos(b)};
        v.eye = {at(rng) * 0.3f, at(rng) * 0.3f, at(rng) * 0.3f};
        v.tan_y = 0.5f;
        DrawList narrow, wide;
        v.tan_x = 0.5f * 4 / 3;
        cull_world(L.view(), v, narrow);
        v.tan_x = 0.5f * 32 / 9;
        cull_world(L.view(), v, wide);
        const ListDiff d = compare(narrow, wide);
        check(d.missing == 0 && d.other_detail == 0 && d.max_morph == 0, "a wide view draws all a narrow one does, the same way");
        std::set<std::uint32_t> got;
        for (const Item& it : wide.items) got.insert(it.instance);
        check(got.size() == wide.items.size(), "no instance twice");
        for (std::uint32_t i = 0; i < L.instances.size(); ++i) {
            const Placement& p = L.placements[i];
            const Vec3 o{p.pos.x - v.eye.x, p.pos.y - v.eye.y, p.pos.z - v.eye.z};
            const auto dot = [](Vec3 x, Vec3 y) { return x.x * y.x + x.y * y.y + x.z * y.z; };
            if (dot(o, v.forward) > 120) continue;
            bool in = false;
            for (int s = 0; s < 60 && !in; ++s) {
                const float x = 3 * u(rng), y = 3 * u(rng), z = 3 * u(rng);
                const Vec3 q{o.x + p.ax.x * x + p.ay.x * y, o.y + p.ax.y * x + p.ay.y * y, o.z + z};
                const float e = dot(q, v.forward);
                in = e > v.near_z && std::fabs(dot(q, v.right)) < v.tan_x * e && std::fabs(dot(q, v.up)) < v.tan_y * e;
            }
            needed += in;
            if (in) check(got.count(i) == 1, "an instance in the picture is drawn");
        }
        drawn += got.size();
    }
    std::printf("random levels: %llu drawn, %llu seen by the samples\n", static_cast<unsigned long long>(drawn), static_cast<unsigned long long>(needed));
    check(needed > 1000 && drawn < needed * 5 / 4, "few drawn that no sample sees");
}
}  // namespace

// What casts into a map of the sun's
void casters() {
    Level L;
    L.add_class(WorldKind::Tie, 0.5f);
    for (Vec3 at : {Vec3{0, 0, 30}, Vec3{0, 0, -30}, Vec3{25, 0, 5}, Vec3{0, 200, 10}, Vec3{60, 0, 10}, Vec3{0, -40, 10}, Vec3{0, 0, 45}}) L.add(at, 0.5f, 40);
    L.add_class(WorldKind::Shrub, 0.5f).has_far = true;
    L.add({0, 0, 49}, 0.5f, 50).far_switch = 10;
    L.add_class(WorldKind::Terrain, 5).first_box = 0;
    L.add({0, 0, -45}, 5, 100);
    L.boxes.push_back({});
    View v;
    const std::uint8_t zones[1] = {0};
    CastView c;  // 50 to each side of the eye, the sun above
    c.right = {1, 0, 0}, c.up = {0, 0, 1}, c.to_sun = {0, 1, 0}, c.side = 50, c.towards = 300, c.away = 20;
    DrawList d;
    cull_casters(L.view(), v, c, d);
    check(d.tested == 9 && d.visible == 7, "casters: all the box holds or has above it");
    const Item *a = find(d, 0, Part::Detail0), *b = find(d, 1, Part::Detail0);
    check(a && near(a->morph, 0.5f), "one that is drawn: as it is drawn");
    check(b && near(b->morph, (30 - 0.5f * std::sqrt(3.0f) - 20) / 20), "one behind the eye: by its distance");
    check(find(d, 2, Part::Detail0) && find(d, 3, Part::Detail2) && !find(d, 4, Part::Detail0) && !find(d, 5, Part::Detail0), "high above it; not beside it, nor under it");
    check(find(d, 6, Part::Detail1), "one past its draw distance still casts");
    check(find(d, 7, Part::Detail0) && find(d, 7, Part::Detail0)->alpha == 1 && !find(d, 7, Part::Far), "a shrub casts whole");
    const Item* g = find(d, 8, Part::Detail0);  // (36 to 54 away: past where its vertices start to go; its depth is behind the eye)
    check(g && g->morph == 1, "a chunk by its distance");
    v.zones = zones;
    cull_casters(L.view(), v, c, d);
    check(d.visible == 7, "whatever the zones");
    L.classes[0].hidden = true;
    cull_casters(L.view(), v, c, d);
    check(d.visible == 2, "a hidden class casts nothing");
}

int main() {
    View v;
    v.forward = {0, 0, 1};
    v.near_z = 0.25f;
    v.depth.scale = -0.01f, v.depth.offset = 0.03f;
    auto p = view_push(v);
    check(p.clip[10] == 0 && p.clip[14] == v.near_z, "default reciprocal depth");
    v.depth.affine_reversed = true;
    p = view_push(v);
    check(p.clip[10] == v.depth.scale && p.clip[14] == v.depth.offset && depth_test_of(v) == 7, "GS depth");
    v.depth.reversed = false;
    check(depth_test_of(v) == 4, "forward depth");
    casters();
    details();
    shrubs();
    terrain();
    zones_and_views();
    random_levels();
    std::printf(g_bad == 0 ? "scene: all checks passed\n" : "scene: %d failed\n", g_bad);
    return g_bad != 0;
}
