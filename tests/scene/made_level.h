// tests/scene/made_level.h: the made-up levels whose pixels the renderers' tests look at (world_render_test.cpp on Vulkan, ../gx2/world_gx2_test.cpp on a
// Wii U): squares and other plain shapes. Texture 0 is the test's own: an array of two layers, 0 white, 1 white with its right half red at half opacity.
#pragma once

#include <rac/scene/world_renderer.h>

#include <cmath>
#include <cstdint>
#include <vector>

namespace made {
using namespace rac::scene;

constexpr std::uint32_t kWhite = 0x80808080u, kRed = 0x80000080u, kGreen = 0x80008000u, kBlue = 0x80800000u;

struct Made {
    std::vector<WorldClass> classes;
    std::vector<WorldInstance> instances;
    std::vector<Placement> places;
    std::vector<Box> boxes;
    std::vector<Vertex> vertices;
    std::vector<TerrainVertex> terrain;
    std::vector<StandIn> stand_ins;
    std::vector<std::uint32_t> indices, colours;
    std::vector<Range> ranges;
    std::vector<Mesh> meshes;
    std::uint32_t generation = 1;
    WorldLevel level() const { return {classes, instances, places, boxes, generation}; }

    // A square of side 2 half, facing the view (z its depth); in `layer`, its morph moving it by `by`
    Mesh::Span quad(float half, std::uint32_t layer, Surface s, Vec3 by = {}, Vec3 at = {}) {
        const auto v0 = static_cast<std::int32_t>(vertices.size());
        const auto i0 = static_cast<std::uint32_t>(indices.size());
        for (int i = 0; i < 4; ++i) {
            Vertex v;
            v.pos = {at.x + ((i & 1) ? half : -half), at.y + ((i & 2) ? half : -half), at.z};
            v.morph = by;
            v.u = (i & 1) ? 1.0f : 0.0f, v.v = (i & 2) ? 1.0f : 0.0f;
            v.colours = vertex_colours(0, 1, 1);
            v.layer = layer;
            vertices.push_back(v);
        }
        for (std::uint32_t k : {0u, 1u, 3u, 0u, 3u, 2u}) indices.push_back(k);
        ranges.push_back({i0, 6, v0, 0, s, true});
        return {static_cast<std::uint32_t>(ranges.size()) - 1, 1};
    }
    WorldClass& add_class(WorldKind k, const Mesh& m) {
        WorldClass c;
        c.kind = k;
        c.first_instance = static_cast<std::uint32_t>(instances.size());
        c.mesh = static_cast<std::uint32_t>(meshes.size());
        c.lod[0] = 20, c.lod[1] = 40, c.lod[2] = 80;
        for (int i = 0; i < 8; ++i) c.box.corner[i] = {(i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : -1.0f, (i & 4) ? 0.1f : -0.1f};
        meshes.push_back(m);
        return classes.emplace_back(c);
    }
    void add(Vec3 at, std::uint32_t own, std::uint32_t far) {
        ++classes.back().instance_count;
        Placement p;
        p.pos = at;
        places.push_back(p);
        WorldInstance in;
        in.bounds = {at, 1.5f};
        in.distance = 200;
        in.colours = static_cast<std::uint32_t>(colours.size());
        colours.push_back(own), colours.push_back(far);
        instances.push_back(in);
    }
};

// One of each thing the world has, each where nothing else is but where said: what is seen of it is in the tests
inline void pixel_level(Made& L) {
    Mesh tie;  // three details of three sizes, the first moving right by 4 as it morphs
    tie.part[0] = L.quad(1, 0, Surface::Opaque, {4, 0, 0});
    tie.part[1] = L.quad(1, 0, Surface::Opaque);
    tie.part[2] = L.quad(1, 0, Surface::Opaque);
    L.add_class(WorldKind::Tie, tie);
    L.add({0, 0, 10}, kRed, kWhite);
    L.add({0, 0, 15}, kGreen, kWhite);   // behind the first
    L.add({-5, 0, 15}, kGreen, kWhite);
    L.add({0, 12, 30}, kRed, kBlue);     // halfway from detail 0 to 1
    Mesh cut;
    cut.part[0] = L.quad(1, 1, Surface::Cutout);
    L.add_class(WorldKind::Shrub, cut);
    L.add({5, 0, 10}, kWhite, kWhite);
    // (behind it, a green thing at depth 14 whose middle the half opaque part's lower half shows)
    Mesh small;
    small.part[0] = L.quad(1, 0, Surface::Opaque);
    L.add_class(WorldKind::Shrub, small);
    L.add({7.7f, -0.6f, 14}, kGreen, kGreen);
    // a far shrub's picture: from its place 2 wide (by 3) and 1 high (by 2), across the way to the eye
    Mesh far;
    far.part[3] = L.quad(1, 0, Surface::Opaque);
    for (int i = 0; i < 4; ++i) {
        Vertex& q = L.vertices[L.vertices.size() - 4 + static_cast<std::size_t>(i)];
        q.pos = {0, (i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : 0.0f};
    }
    L.add_class(WorldKind::Shrub, far).has_far = true;
    L.add({-30, 10, 60}, kRed, kRed);
    L.stand_ins.resize(L.instances.size());
    L.stand_ins.back() = {3, 2, kBlue, 0};
    Mesh glass;
    glass.part[0] = L.quad(1, 0, Surface::Blend);
    L.add_class(WorldKind::Shrub, glass);
    L.add({-4, 1.2f, 12}, 0x40000080u, kWhite);  // half red before the green one
    Mesh fades;  // a near side, then a far one, which is drawn after it
    fades.part[0] = L.quad(1, 0, Surface::Opaque);
    L.quad(1, 1, Surface::Opaque, {}, {0, 0, 1});
    fades.part[0].count = 2;
    L.add_class(WorldKind::Shrub, fades);
    L.add({-8, -4, 20}, kWhite, kWhite);
    L.instances.back().distance = 27.5f;
    // one chunk: a square at depth 30, its vertices of detail 0 halfway to others 4 higher, which are of detail 1 and, at depth
    // 60, halfway to others 2 to the right. So the square is drawn 2 higher and 0.5 to the right
    Mesh ground;
    {
        const auto i0 = static_cast<std::uint32_t>(L.indices.size());
        const auto corner = [&](int i, Vec3 by, std::uint32_t detail, std::uint32_t parent) {
            TerrainVertex q;
            q.pos = {((i & 1) ? 1.0f : -1.0f) + by.x, -10 + ((i & 2) ? 1.0f : -1.0f) + by.y, by.z};
            q.detail = detail, q.parents[0] = q.parents[1] = parent;
            L.terrain.push_back(q);
        };
        for (int i = 0; i < 4; ++i) corner(i, {0, 0, 30}, 0, 4 + static_cast<std::uint32_t>(i));
        for (int i = 0; i < 4; ++i) corner(i, {0, 4, 60}, 1, 8 + static_cast<std::uint32_t>(i));
        for (int i = 0; i < 4; ++i) corner(i, {2, 4, 60}, 2, 0);
        for (std::uint32_t k : {0u, 1u, 3u, 0u, 3u, 2u}) L.indices.push_back(k);
        L.ranges.push_back({i0, 6, 0, 0, Surface::Opaque, true});
        ground.part[0] = {static_cast<std::uint32_t>(L.ranges.size()) - 1, 1};
    }
    L.add_class(WorldKind::Terrain, ground);
    L.add({0, 0, 0}, kBlue, kBlue);
    L.instances.back().bounds = {{0, -10, 30}, 2};
    L.boxes.push_back({});
    for (int i = 0; i < 8; ++i) L.boxes[0].corner[i] = {(i & 1) ? 1.0f : -1.0f, (i & 2) ? -7.0f : -11.0f, (i & 4) ? 30.1f : 29.9f};
    Mesh rich;  // its colour is one of many, and halfway to the next detail still its own
    rich.part[0] = L.quad(1, 0, Surface::Opaque);
    for (std::size_t i = L.vertices.size() - 4; i < L.vertices.size(); ++i) L.vertices[i].colours = vertex_colour(1500);
    L.add_class(WorldKind::Tie, rich);
    L.add({15, 10, 30}, kRed, kRed);
    L.colours.resize(L.instances.back().colours + 1501, kGreen);
    L.colours.back() = kBlue;
}

// 6000 things of 100 classes, some 400, 200 and 100 triangles each by their detail
inline void crowd_level(Made& L) {
    for (int c = 0; c < 100; ++c) {
        Mesh m;
        for (int d = 0; d < 3; ++d) {  // a class: some 400, 200, 100 triangles
            const int n = d == 0 ? 14 : d == 1 ? 10 : 7;
            const auto v0 = static_cast<std::int32_t>(L.vertices.size());
            const auto i0 = static_cast<std::uint32_t>(L.indices.size());
            for (int y = 0; y <= n; ++y)
                for (int x = 0; x <= n; ++x) {
                    const float a = 6.2831853f * static_cast<float>(x) / static_cast<float>(n), e = 3.1415927f * static_cast<float>(y) / static_cast<float>(n);
                    Vertex vt;
                    vt.pos = {2 * std::cos(a) * std::sin(e), 2 * std::cos(e), 2 * std::sin(a) * std::sin(e)};
                    vt.colours = vertex_colours(0, 1, 1);
                    L.vertices.push_back(vt);
                }
            for (int y = 0; y < n; ++y)
                for (int x = 0; x < n; ++x) {
                    const auto k = static_cast<std::uint32_t>(y * (n + 1) + x), o = static_cast<std::uint32_t>(n + 1);
                    for (std::uint32_t i : {k, k + 1, k + o, k + 1, k + o + 1, k + o}) L.indices.push_back(i);
                }
            L.ranges.push_back({i0, static_cast<std::uint32_t>(L.indices.size()) - i0, v0, 0, Surface::Opaque, true});
            m.part[d] = {static_cast<std::uint32_t>(L.ranges.size()) - 1, 1};
        }
        L.add_class(WorldKind::Tie, m);
        for (int i = 0; i < 60; ++i) L.add({static_cast<float>((i * 37 + c * 11) % 200) - 100, static_cast<float>((i * 53 + c * 7) % 60) - 30, static_cast<float>((i * 29 + c * 17) % 180)}, kWhite, kRed);
    }
    for (auto& c : L.classes)
        for (auto& k : c.box.corner) k = {k.x * 2, k.y * 2, k.z * 20};
}
}  // namespace made
