// tests/scene/world_render_test.cpp: rac/scene/world_renderer.h and object_renderer.h on a headless Vulkan device, a made-up level's pixels looked at.
// world_render_test <dir of the .spv> <GPU index> [bench]; run_gpu.sh builds and runs it.
#include <rac/scene/cast.h>
#include <rac/scene/light.h>
#include <rac/scene/object_renderer.h>
#include <rac/scene/shadow_renderer.h>
#include <rac/scene/effect_renderer.h>
#include <rac/scene/surface_renderer.h>
#include <rac/scene/ui_renderer.h>
#include <rac/scene/sky_renderer.h>
#include <rac/scene/world_renderer.h>
#include <rac/scene/world_steps.h>

#include "../gpu_vk/headless.h"
#include "made_level.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

using namespace rac::scene;
using namespace made;
namespace gpu = rac::gpu;

namespace {
int g_bad = 0;
void check(bool ok, const char* what) {
    std::printf("[world] %s: %s\n", what, ok ? "ok" : "FAILED");
    g_bad += !ok;
}
std::vector<char> file(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
constexpr gpu::ShaderId kLitFirst = 80, kCastFirst = 96, kCutFirst = 112, kShineFirst = 120;
constexpr std::uint32_t W = 160, H = 90;
constexpr float kAspect = static_cast<float>(W) / static_cast<float>(H);

struct Bench {
    gpu::Device& dev;
    gpu::Image *target, *depth, *tex;
    gpu::Buffer *staging, *back;
    std::uint32_t w, h;
    int at = 0;
    SunLight sun;  // (frame, objects: handed to the renderer when it is on)
    bool apart = false;  // (frame: worked out before its slot is waited for, as on another thread)
    bool near_first = false;  // (frame)
    const gpu::Image* cascades = nullptr;
    std::vector<PointLight> points;
    std::vector<Glow> glows;
    Bench(gpu::Device& d, std::uint32_t w_, std::uint32_t h_) : dev(d), w(w_), h(h_) {
        target = dev.make_image(gpu::ImageKind::Target, w, h, 1, 1);
        depth = dev.make_image(gpu::ImageKind::Depth, w, h, 1, 1);
        tex = dev.make_image(gpu::ImageKind::Texture, 2, 2, 2, 1);  // layer 0 white; layer 1 white, its right half red at half opacity
        staging = dev.make_buffer(gpu::BufferKind::Staging, 32);
        back = dev.make_buffer(gpu::BufferKind::Readback, std::uint64_t{4} * w * h);
        const std::uint32_t px[8] = {~0u, ~0u, ~0u, ~0u, ~0u, 0x800000ffu, ~0u, 0x800000ffu};
        std::memcpy(staging->ptr, px, sizeof px);
        dev.begin_slot(0);
        dev.upload_image(tex, 0, 0, staging, 0);
        dev.upload_image(tex, 1, 0, staging, 16);
        dev.sample(tex);
        dev.submit_slot(0);
        dev.wait_slot(0);
    }
    ~Bench() {
        dev.wait_idle();
        dev.destroy(target), dev.destroy(depth), dev.destroy(tex), dev.destroy(staging), dev.destroy(back);
    }
    // The view's picture, on the next slot
    void frame(WorldRenderer& r, const WorldLevel& level, const View& v, std::span<const Relit> relit = {}, bool read = true, const Wind& wind = {}, std::span<const Moved> moved = {}) {
        static DrawList list;
        static std::vector<std::uint32_t> seen;
        seen.clear();
        if (apart) r.change(relit, wind, moved), relit = {}, moved = {};
        cull_world(level, v, list);
        if (near_first) r.near_first(v, list);
        if (apart) r.prepare(v, list, seen);
        dev.wait_slot(at);
        dev.begin_slot(at);
        r.begin_frame(at, relit, wind, moved);
        if (sun.on) r.set_light(sun, kLitFirst, cascades, points, glows);
        const float clear[4] = {0, 0, 0, 1}, far = v.depth.reversed ? 0.0f : 1.0f;
        dev.pass_begin(0, "world");
        dev.begin_rendering(target, depth, clear, &far);
        dev.set_viewport(0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1);
        dev.set_scissor({0, 0, w, h});
        if (!r.draw(v, list, {}, seen)) check(false, "draw");
        dev.end_rendering();
        dev.pass_end();
        if (read) dev.read_image(target, back, 0);
        dev.submit_slot(at);
        if (read) dev.wait_slot(at);
        at ^= 1;
    }
    // The objects' alone, seen by each view one over the other
    void objects(ObjectRenderer& r, std::span<const Object> o, std::span<const Placement> joints, std::span<const View> views, bool read = true, MixedOrder order = MixedOrder::FarToNear) {
        static ObjectList list;
        dev.wait_slot(at);
        dev.begin_slot(at);
        if (!r.begin_frame(at, o, joints)) check(false, "begin_frame");
        if (sun.on) r.set_light(sun, kLitFirst, cascades, points, glows);
        const float clear[4] = {0, 0, 0, 1}, far = 0.0f;
        dev.pass_begin(0, "objects");
        dev.begin_rendering(target, depth, clear, &far);
        dev.set_viewport(0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1);
        dev.set_scissor({0, 0, w, h});
        for (const View& v : views) {
            cull_objects(o, v, list, order);
            if (!r.draw(v, list)) check(false, "draw");
        }
        dev.end_rendering();
        dev.pass_end();
        if (read) dev.read_image(target, back, 0);
        dev.submit_slot(at);
        if (read) dev.wait_slot(at);
        at ^= 1;
    }
    // The pixel where the view sees `p`
    std::uint32_t at_point(const View& v, Vec3 p) const {
        const Vec3 d{p.x - v.eye.x, p.y - v.eye.y, p.z - v.eye.z};
        const auto dot = [&](const Vec3& a) { return a.x * d.x + a.y * d.y + a.z * d.z; };
        const float z = dot(v.forward), x = dot(v.right) / (z * v.tan_x), y = -dot(v.up) / (z * v.tan_y);
        const auto px = static_cast<std::uint32_t>((x * 0.5f + 0.5f) * static_cast<float>(w)), py = static_cast<std::uint32_t>((y * 0.5f + 0.5f) * static_cast<float>(h));
        std::uint32_t c = 0;
        if (px < w && py < h) std::memcpy(&c, back->ptr + std::size_t{4} * (std::size_t{py} * w + px), 4);
        return c;
    }
};
// How far apart two pictures are: how many of their bytes, and by how much at most
bool same(const std::vector<std::uint8_t>& a, const std::uint8_t* b, int most) {
    std::size_t n = 0;
    int worst = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const int d = std::abs(static_cast<int>(a[i]) - b[i]);
        n += d != 0, worst = std::max(worst, d);
    }
    if (n != 0) std::printf("[world]   %zu of %zu bytes apart, by %d at most\n", n, a.size(), worst);
    return worst <= most;
}
// The sun behind the eye (towards -z) and what it meets first: everything left of x 0 is hidden, and all that only the far cascade
// holds. The near one, 16 to a side, fills a quarter of its layer; the far one is 128 to a side
struct Cascades {
    static constexpr std::uint32_t kSide = 64;
    gpu::Device& dev;
    gpu::Image* map;
    explicit Cascades(gpu::Device& d, SunLight& sun) : dev(d), map(d.make_image(gpu::ImageKind::DepthLayers, kSide, kSide, 2, 1)) {
        gpu::Buffer* b = dev.make_buffer(gpu::BufferKind::Staging, std::uint64_t{4} * kSide * kSide * 2);
        std::vector<float> z(kSide * kSide * 2, 0.0f);
        for (std::uint32_t y = 0; y < kSide; ++y)
            for (std::uint32_t x = 16; x < 32; ++x) z[y * kSide + x] = 1.0f;
        std::memcpy(b->ptr, z.data(), z.size() * 4);
        dev.begin_slot(0);
        for (std::uint32_t k = 0; k < 2; ++k) dev.upload_image(map, k, 0, b, std::uint64_t{4} * kSide * kSide * k);
        dev.sample(map);
        dev.submit_slot(0);
        dev.wait_slot(0);
        dev.destroy(b);
        sun.cascade_count = 2;
        for (std::uint32_t k = 0; k < 2; ++k) {
            SunLight::Cascade& c = sun.cascades[k];
            const float side = k == 0 ? 16.0f : 128.0f;
            c.to_map[0] = c.to_map[5] = 1 / side, c.to_map[10] = 0.01f, c.to_map[12] = c.to_map[13] = 0.5f, c.to_map[15] = 1;
            c.part = k == 0 ? 0.5f : 1.0f, c.texel = side / (static_cast<float>(kSide) * c.part);
        }
    }
    ~Cascades() { dev.wait_idle(), dev.destroy(map); }
};
bool is(std::uint32_t c, int r, int g, int b, int tol = 2) {
    const auto near = [&](std::uint32_t v, int want) { return std::abs(static_cast<int>(v & 255u) - want) <= tol; };
    return near(c, r) && near(c >> 8, g) && near(c >> 16, b);
}
void show(const char* what, std::uint32_t c) { std::printf("[world]   %s: %u %u %u\n", what, c & 255, c >> 8 & 255, c >> 16 & 255); }

// A floor under the eye, in two triangles sharing the diagonal. One has one vertex left, the other two.
// Red at the back edge, blue at the front. Both the colour and the fog of a new corner come from its edge.
void near_floor(gpu::Device& dev) {
    Bench t(dev, W, H);
    View v;
    v.near_z = 1, v.tan_y = 1;
    v.fog_near = 1, v.fog_far = 4, v.fog_far_clear = 0.5f;
    constexpr float height = 0.75f, far_z = 4;
    for (float z : {-2.0f, 0.5f}) {
        Made L;
        L.terrain.resize(1);  // nonzero base and an index range starting off a multiple of three
        Box box;
        for (int i = 0; i < 4; ++i) {
            Vec3 p{(i & 1) ? 4.0f : -4.0f, -height, (i & 2) ? far_z : z};
            box.corner[i] = box.corner[i + 4] = p;
            L.terrain.push_back({p, 0, 0, (i & 2) ? 0u : 1u});
        }
        L.boxes.push_back(box);
        L.indices = {0, 0, 1, 3, 0, 3, 2};
        L.ranges.push_back({1, 6, 1, 0, Surface::Cutout});
        Mesh floor;
        floor.part[0] = {0, 1};
        L.add_class(WorldKind::Terrain, floor);
        L.add({}, kRed, kBlue);
        L.instances[0].bounds.radius = 6;
        WorldRenderer r(dev, 1, 2);
        const Texture tex[] = {{t.tex, {}, 0}};
        std::string error;
        if (!r.load(L.level(), {{}, L.terrain, L.indices, L.ranges, L.meshes, tex, {}, L.colours}, error)) return check(false, error.c_str());
        r.set_cut(kCutFirst);
        for (int pass = 0; pass < 3; ++pass) {
            t.sun.on = pass == 1;
            v.cut.on = pass == 2, v.cut.normal = {1, 0, 0};
            t.frame(r, L.level(), v);
            const float cut = (v.near_z - z) / (far_z - z);
            bool ok = true;
            for (unsigned y = 54; y < 78; ++y) {
                const float down = (y + 0.5f) * 2 / H - 1;
                const float screen = (down - height / far_z) / (height / v.near_z - height / far_z);
                const float red = 1 - screen * (1 - cut);
                const float clear = 0.5f + screen * (1 - cut) * 0.5f;
                for (unsigned x = 1; x < W - 1; ++x) {
                    std::uint32_t pixel;
                    std::memcpy(&pixel, t.back->ptr + 4 * (y * W + x), 4);
                    if (v.cut.on && x < W / 2) ok &= is(pixel, 0, 0, 0);
                    else ok &= is(pixel, static_cast<int>(std::lround(255 * red * clear)), 0, static_cast<int>(std::lround(255 * (1 - red) * clear)), 1);
                }
            }
            check(ok, v.cut.on ? "floor clipped by the near plane and the view's cut" : t.sun.on ? "lit floor at the near plane" :
                      z < 0 ? "floor behind the eye: colour and fog after clipping" : "floor between the eye and the near plane");
        }
    }

    // A wide triangle cut first by the left side of the GS area. In screen space the fan
    // starts at C (1, 1/4), then BC (-4, 4), AB (-4, 1), A (-2, 1/2). The other diagonal
    // would give a different colour over the visible floor.
    Made L;
    L.terrain = {{{-4, -1, 2}, 0, 0, 1}, {{-4, -1, -2}, 0, 0, 1}, {{4, -1, 4}, 0, 0, 0}};
    Box box;
    for (int i = 0; i < 8; ++i) box.corner[i] = L.terrain[i % 3].pos;
    L.boxes.push_back(box);
    L.indices = {0, 1, 2};
    L.ranges.push_back({0, 3});
    Mesh floor;
    floor.part[0] = {0, 1};
    L.add_class(WorldKind::Terrain, floor);
    L.add({}, kRed, kBlue);
    L.instances[0].bounds.radius = 6;
    WorldRenderer r(dev, 1, 2);
    const Texture tex[] = {{t.tex, {}, 0}};
    std::string error;
    if (!r.load(L.level(), {{}, L.terrain, L.indices, L.ranges, L.meshes, tex, {}, L.colours}, error)) return check(false, error.c_str());
    v = View{};
    v.near_z = 0.125f, v.tan_y = 1;
    t.apart = true;
    t.frame(r, L.level(), v);
    bool ok = true;
    for (unsigned y = 70; y < 82; ++y) {
        for (unsigned x = 28; x < 56; ++x) {
            const float c = ((x + 0.5f) * 2 / W - 1 + 4) / 5;
            const float bc = ((y + 0.5f) * 2 / H - 1 - 1 + 0.75f * c) / 3;
            const float red = c + 0.375f * bc;  // B to C meets x = -4z three eighths along the edge
            std::uint32_t pixel;
            std::memcpy(&pixel, t.back->ptr + 4 * (y * W + x), 4);
            ok &= is(pixel, static_cast<int>(std::lround(255 * red)), 0, static_cast<int>(std::lround(255 * (1 - red))), 1);
        }
    }
    check(ok, "the floor reaches the side of the GS drawing area before the near plane");
}

// A class's own threshold: what is as opaque as that covers, and hides a cutout drawn after it
void own_cutout(gpu::Device& dev) {
    Bench t(dev, W, H);
    for (const float own : {0.0f, 0.4f}) {
        Made L;
        Mesh cut;
        cut.part[0] = L.quad(1, 1, Surface::Cutout);
        L.add_class(WorldKind::Shrub, cut).cutout = own;
        L.add({5, 0, 10}, kWhite, kWhite);
        Mesh behind;
        behind.part[0] = L.quad(1, 1, Surface::Cutout);
        L.add_class(WorldKind::Shrub, behind);
        L.add({8.2f, 0, 14}, kGreen, kGreen);
        const Texture tex[1] = {{t.tex, {}, 3}};
        WorldRenderer r(dev, 1, 2);
        std::string error;
        const WorldMeshes m{L.vertices, L.terrain, L.indices, L.ranges, L.meshes, tex, L.stand_ins, L.colours};
        check(r.load(L.level(), m, error), "two cutouts on the GPU");
        View v;
        v.tan_y = 0.6f, v.tan_x = 0.6f * kAspect;
        t.frame(r, L.level(), v);
        const std::uint32_t half = t.at_point(v, {5.5f, 0, 10});
        show(own == 0 ? "half opaque, the level's threshold" : "half opaque, over its class's threshold", half);
        check(own == 0 ? is(half, 128, 127, 0) : is(half, 128, 0, 0), "a cutout's threshold, the level's or its class's");
        check(is(t.at_point(v, {4.5f, 0, 10}), 255, 255, 255), "what covers either way");
    }
}

// A far shrub's picture of no size (StandIn::local): its own four corners, turned and placed as the shrub is, whatever the eye
void fixed_picture(gpu::Device& dev) {
    Bench t(dev, W, H);
    for (const std::uint32_t local : {0u, 1u}) {
        Made L;
        Mesh far;
        far.part[3] = L.quad(1, 0, Surface::Opaque);
        for (std::size_t i = 0; i < 4; ++i) {
            Vertex& q = L.vertices[i];
            q.pos = {0, (i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : 0.0f};
            q.morph = {(i & 1) ? 12.0f : -4.0f, (i & 2) ? 2.0f : -2.0f, 0};  // 16 long on one side, 4 on the other
        }
        L.add_class(WorldKind::Shrub, far).has_far = true;
        L.add({10, 0, 60}, kRed, kRed);
        L.instances.back().bounds.radius = 12;
        L.places.back().ax = {0, 1, 0}, L.places.back().ay = {-1, 0, 0};  // a quarter turn: what was long stands up
        L.stand_ins.push_back({0, 0, kBlue, local});
        const Texture tex[1] = {{t.tex, {}, 3}};
        WorldRenderer r(dev, 1, 2);
        std::string error;
        const WorldMeshes m{L.vertices, L.terrain, L.indices, L.ranges, L.meshes, tex, L.stand_ins, L.colours};
        check(r.load(L.level(), m, error), "a far picture with corners of its own on the GPU");
        for (const float x : {0.0f, 20.0f}) {
            View v;
            v.tan_y = 0.6f, v.tan_x = 0.6f * kAspect, v.eye.x = x;
            t.frame(r, L.level(), v);
            const auto there = [&](Vec3 p) { return is(t.at_point(v, p), 0, 0, local != 0 ? 255 : 0); };
            check(there({10, 0, 60}) && there({11.2f, 10.5f, 60}) && there({8.8f, -3, 60}), local != 0 ? "a far picture's own corners" : "a far picture of no size");
            check(is(t.at_point(v, {10, -5.5f, 60}), 0, 0, 0) && is(t.at_point(v, {10, 13.5f, 60}), 0, 0, 0) &&
                      is(t.at_point(v, {13.5f, 0, 60}), 0, 0, 0) && is(t.at_point(v, {6.5f, 0, 60}), 0, 0, 0), "nothing outside a far picture's own corners");
        }
        dev.wait_idle();
    }
}

// A surface that adds: over what covers behind it, wherever that is in the list; it hides what is mixed behind it
void adding(gpu::Device& dev) {
    Bench t(dev, W, H);
    Made L;
    Mesh pane;
    pane.part[0] = L.quad(1, 0, Surface::Add);
    L.ranges.back().adds = 0.5f;
    L.add_class(WorldKind::Tie, pane);
    L.add({0, 0, 10}, 0x00000080u, kWhite);  // red, its alpha 0: it does not count
    L.add({5, 0, 10}, 0x00000080u, kWhite);
    Mesh wall;
    wall.part[0] = L.quad(1, 0, Surface::Opaque);
    L.add_class(WorldKind::Tie, wall);
    L.add({0, 0, 14}, kGreen, kWhite);
    L.add({-5, 0, 14}, kGreen, kWhite);
    Mesh thin;  // a quarter of it, by its alpha
    thin.part[0] = L.quad(1, 0, Surface::Add);
    L.ranges.back().adds = -1;
    L.add_class(WorldKind::Tie, thin);
    L.add({-3.6f, 0, 10}, 0x20000080u, kWhite);
    Mesh open;  // it hides nothing
    open.part[0] = L.quad(1, 0, Surface::Add);
    L.ranges.back().adds = 0.5f, L.ranges.back().hides = false;
    L.add_class(WorldKind::Tie, open);
    L.add({5, 3, 10}, 0x00000080u, kWhite);
    Mesh glass;
    glass.part[0] = L.quad(1, 0, Surface::Blend);
    L.add_class(WorldKind::Shrub, glass);
    L.add({7, 0, 14}, 0x40008000u, kWhite);
    L.add({7, 4.2f, 14}, 0x40008000u, kWhite);
    const Texture tex[1] = {{t.tex, {}, 3}};
    WorldRenderer r(dev, 1, 2);
    std::string error;
    const WorldMeshes m{L.vertices, L.terrain, L.indices, L.ranges, L.meshes, tex, L.stand_ins, L.colours};
    check(r.load(L.level(), m, error), "a pane that adds on the GPU");
    View v;
    v.tan_y = 0.6f, v.tan_x = 0.6f * kAspect;
    t.frame(r, L.level(), v);
    show("half red over green", t.at_point(v, {0, 0, 10}));
    show("half red over what is mixed", t.at_point(v, {5, 0, 10}));
    check(is(t.at_point(v, {0, 0, 10}), 128, 255, 0), "what adds, over what covers behind it");
    check(is(t.at_point(v, {5, 0, 10}), 128, 0, 0), "what adds hides what is mixed behind it");
    check(is(t.at_point(v, {-3.6f, 0, 10}), 64, 255, 0), "what adds by its alpha");
    check(is(t.at_point(v, {5, 3, 10}), 64, 128, 0), "what adds and hides nothing: what is mixed behind it, over it");
}

// What mirrors, over what it is on: added by its alpha, added evenly, put in its place
void mirroring(gpu::Device& dev) {
    Bench t(dev, W, H);
    gpu::Image* picture = dev.make_image(gpu::ImageKind::Texture, 2, 2, 1, 1);  // (white)
    dev.begin_slot(0);
    dev.upload_image(picture, 0, 0, t.staging, 0);
    dev.sample(picture);
    dev.submit_slot(0);
    dev.wait_slot(0);
    Made L;
    std::vector<ShineVertex> over;
    std::vector<std::uint32_t> corners;
    std::vector<ShineRange> ranges;
    std::vector<Mesh> shines;
    const auto pane = [&](float x, float even, bool replaces) {
        Mesh m, shine;
        m.part[0] = L.quad(1, 0, Surface::Opaque);
        const auto v0 = static_cast<std::uint32_t>(over.size()), i0 = static_cast<std::uint32_t>(corners.size());
        for (std::size_t i = L.vertices.size() - 4; i < L.vertices.size(); ++i) {
            Vertex& v = L.vertices[i];
            v.pos.z = 0.5f * v.pos.x;
            over.push_back({v.pos, v.morph, v.u, v.v, v.colours, v.layer, 0x3ffu, 0x80800000u});  // blue
        }
        for (std::uint32_t k : {0u, 1u, 3u, 0u, 3u, 2u}) corners.push_back(v0 + k);
        ShineRange r;
        r.first_index = i0, r.index_count = 6, r.texture = 0, r.picture = 1, r.mirror = Mirror::Facing, r.even = even, r.replaces = replaces;
        ranges.push_back(r);
        shine.part[0] = {static_cast<std::uint32_t>(ranges.size()) - 1, 1};
        shines.push_back(shine);
        L.add_class(WorldKind::Tie, m);
        for (Vec3& p : L.classes.back().box.corner) p.z = 0.5f * p.x;
        L.add({x, 0, 10}, 0x40008000u, kWhite);  // green, half of its alpha
    };
    pane(-4, -1, false), pane(0, 0.25f, false), pane(4, 1, true);
    const Texture tex[2] = {{t.tex, {}, 3}, {picture, {}, 3}};
    WorldMeshes m{L.vertices, L.terrain, L.indices, L.ranges, L.meshes, tex, L.stand_ins, L.colours};
    m.shine_vertices = over, m.shine_indices = corners, m.shine_ranges = ranges, m.shines = shines;
    std::string error;
    {
        WorldRenderer r(dev, 1, 2);
        r.set_shine(kShineFirst);
        check(r.load(L.level(), m, error), "what mirrors on the GPU");
        View v;
        v.tan_y = 0.6f, v.tan_x = 0.6f * kAspect;
        t.frame(r, L.level(), v);
        check(is(t.at_point(v, {-4, 0, 10}), 0, 255, 128), "a mirror by the alpha");
        check(is(t.at_point(v, {0, 0, 10}), 0, 255, 64), "a mirror, evenly");
        check(is(t.at_point(v, {4, 0, 10}), 0, 0, 255), "a mirror in place of what is under it");
        v.near_z = 10;
        t.frame(r, L.level(), v);
        check(is(t.at_point(v, {-0.5f, 0, 9.75f}), 0, 0, 0) && is(t.at_point(v, {0.5f, 0, 10.25f}), 0, 255, 64),
              "the clipped mirror and its surface agree in depth");
        dev.wait_idle();
    }
    dev.destroy(picture);
}

// A square of 128 triangles whose plainer shape has two (world_steps.h): given with the level, after it, and named but not there
void plainer(gpu::Device& dev) {
    Bench t(dev, W, H);
    Made L;
    for (int i = 0; i < 81; ++i) {
        Vertex v;
        v.pos = {static_cast<float>(i % 9) * 0.25f - 1, static_cast<float>(i / 9) * 0.25f - 1, 0};
        v.u = static_cast<float>(i % 9) * 0.125f, v.v = static_cast<float>(i / 9) * 0.125f;
        v.colours = vertex_colours(0, 1, 1);
        L.vertices.push_back(v);
    }
    for (std::uint32_t i = 0; i < 64; ++i)
        for (const std::uint32_t k : {0u, 1u, 10u, 0u, 10u, 9u}) L.indices.push_back(i / 8 * 9 + i % 8 + k);
    L.ranges.push_back({0, 384, 0, 0, Surface::Opaque, true});
    Mesh sheet;
    sheet.part[0] = {0, 1};
    L.add_class(WorldKind::Shrub, sheet);
    L.add({0, 0, 10}, kRed, kRed);
    const Texture tex[1] = {{t.tex, {}, 3}};
    const WorldMeshes m{L.vertices, L.terrain, L.indices, L.ranges, L.meshes, tex, L.stand_ins, L.colours};
    WorldSteps s;
    check(world_steps(L.level(), m, s), "the plainer shapes");
    View v;
    v.tan_y = 0.6f, v.tan_x = 0.6f * kAspect;
    std::vector<std::uint8_t> whole;
    for (int way = 0; way < 4; ++way) {
        if (way == 1) std::copy_n(s.shapes.begin(), kWorldSteps, L.classes[0].steps), v.detail_error = v.tan_x / static_cast<float>(W);
        WorldMeshes with = m;
        if (way == 1) with.step_indices = s.indices, with.step_ranges = s.ranges;
        WorldRenderer r(dev, 1, 2);
        std::string error;
        check(r.load(L.level(), with, error), "a level with plainer shapes");
        if (way == 2) {
            const std::size_t bytes = s.indices.size() * sizeof(std::uint32_t);
            gpu::Buffer* const b = dev.make_buffer(gpu::BufferKind::Index, bytes);
            std::memcpy(b->ptr, s.indices.data(), bytes), dev.wrote(b, 0, bytes);
            r.set_steps(b, s.ranges, false);
        }
        t.frame(r, L.level(), v);
        if (way == 0) whole.assign(t.back->ptr, t.back->ptr + std::size_t{4} * W * H);
        check(r.stats().triangles == (way == 0 || way == 3 ? 128u : 2u), "a thing's triangles, its own or its plainer shape's");
        check(is(t.at_point(v, {0.2f, 0.1f, 10}), 255, 0, 0) && same(whole, t.back->ptr, 0), "the same picture in the plainer shape");
    }
}

void pixels(gpu::Device& dev, bool apart = false) {
    if (apart) std::printf("[world] the same, each frame worked out apart from its drawing\n");
    Bench t(dev, W, H);
    t.apart = apart;
    Made L;
    pixel_level(L);

    const Texture tex[1] = {{t.tex, {}, 3}};
    WorldRenderer r(dev, 1, 2);
    std::string error;
    const WorldMeshes m{L.vertices, L.terrain, L.indices, L.ranges, L.meshes, tex, L.stand_ins, L.colours};
    check(r.load(L.level(), m, error), "the level on the GPU");
    View v;
    v.tan_y = 0.6f, v.tan_x = 0.6f * kAspect;
    t.frame(r, L.level(), v);
    const auto px = [&](Vec3 p) { return t.at_point(v, p); };
    check(is(px({0, 0, 10}), 255, 0, 0), "the near one hides the far one");
    check(is(px({-5, -0.5f, 15}), 0, 255, 0), "another instance, its own colour");
    check(is(px({0, 7, 10}), 0, 0, 0), "nothing where nothing is");
    const std::uint32_t mid = px({2, 12, 30});
    show("halfway: red to blue, moved by 2", mid);
    check(is(mid, 128, 0, 128) && is(px({0.5f, 12, 30}), 0, 0, 0), "a tie halfway: its shape and its colour");
    check(is(px({15, 10, 30}), 0, 0, 255), "a vertex whose colour is past the first 1024");
    check(is(px({4.5f, 0, 10}), 255, 255, 255) && is(px({5.5f, 0, 10}), 128, 127, 0) && is(px({5.5f, 0.7f, 10}), 128, 0, 0),
          "a cutout: what covers, and what lets a thing behind it through");
    const std::uint32_t g = px({-4, 0.4f, 12});
    show("half red over green", g);
    check(is(g, 128, 127, 0), "what mixes, over what is behind");
    const std::uint32_t side = px({-7.5f, -4, 20});
    show("one that fades", side);
    check((side & 255) > 160 && (side & 255) < 250 && is(side, side & 255, side & 255, side & 255), "one that fades: its near side hides its far one");
    // (the middle of the parents, at depth 60 and halfway there: the square at depth 45, its centre at x 0.5, y -8)
    check(is(px({0.5f, -8, 45}), 0, 0, 255) && is(px({1.1f, -8, 45}), 0, 0, 255) && is(px({-1.2f, -8, 45}), 0, 0, 0) && is(px({0.5f, -9.8f, 45}), 0, 0, 0) &&
              is(px({0, -10, 30}), 0, 0, 0),
          "the terrain's vertices, each on its way to others on theirs");
    check(is(px({-30, 10, 61}), 0, 0, 255) && is(px({-30, 14, 61}), 0, 0, 0), "a far shrub's picture");
    check(r.stats().not_drawn == 0, "nothing left out");
    std::printf("[world]   %u draws, %u instances\n", r.stats().draws, r.stats().instances);

    // the same for a picture another renderer shares: nearer is less, the rows from the bottom up
    View o = v;
    o.depth = {false, 1000.0f / 999.9f, -0.1f * 1000.0f / 999.9f}, o.rows_up = true;
    t.frame(r, L.level(), o);
    const auto low = [&](Vec3 p) { return t.at_point(v, {p.x, -p.y, p.z}); };  // (the view looks along z from 0: upside down)
    check(is(low({0, 0, 10}), 255, 0, 0) && is(low({-5, -0.5f, 15}), 0, 255, 0) && is(low({2, 12, 30}), 128, 0, 128) && is(low({-4, 0.4f, 12}), 128, 127, 0) &&
              is(low({0.5f, -8, 45}), 0, 0, 255) && is(low({-30, 10, 61}), 0, 0, 255),
          "the other way of depth, the rows from the bottom up");

    // another eye, turned half round: the same world from behind
    View b = v;
    b.eye = {0, 0, 30}, b.forward = {0, 0, -1}, b.right = {-1, 0, 0};
    t.frame(r, L.level(), b);
    check(is(t.at_point(b, {0, 0, 15}), 0, 255, 0), "from behind, the other one is in front");

    const auto picture = [&] { return std::vector<std::uint8_t>(t.back->ptr, t.back->ptr + t.back->size); };
    for (const View& w : {v, o, b}) {  // what covers from the nearest on: the same picture of as many draws
        t.frame(r, L.level(), w);
        const std::vector<std::uint8_t> plain = picture();
        const std::uint32_t draws = r.stats().draws;
        t.near_first = true;
        t.frame(r, L.level(), w);
        check(same(plain, t.back->ptr, 0) && r.stats().draws == draws && r.stats().not_drawn == 0, "the nearest first: the same picture");
        t.near_first = false;
        DrawList l;
        cull_world(L.level(), w, l);
        const DrawList was = l;
        r.near_first(w, l);
        const auto nearest = [&](const Item& i) {
            const auto& k = L.instances[i.instance].bounds;
            return (k.centre.x - w.eye.x) * w.forward.x + (k.centre.y - w.eye.y) * w.forward.y + (k.centre.z - w.eye.z) * w.forward.z - k.radius;
        };
        bool ordered = !l.covering.empty();
        std::size_t whole = 0, chunks = 0;
        std::vector<int> times(l.groups.size());
        for (const DrawList::Run& u : l.covering) {
            ++times[u.group];
            const Group& g = l.groups[u.group];
            const bool ground = L.classes[g.cls].kind == WorldKind::Terrain;
            for (std::uint32_t i = 1; ground && i < u.count; ++i) ordered &= nearest(l.items[l.covering_chunks[u.first + i - 1]]) <= nearest(l.items[l.covering_chunks[u.first + i]]);
            for (std::uint32_t i = 1; g.cls == 0 && i < g.count; ++i) ordered &= nearest(l.items[g.first + i - 1]) <= nearest(l.items[g.first + i]);
            whole += ground ? 0 : 1, chunks += ground ? u.count : 0;
        }
        for (std::size_t i = 0; i < times.size(); ++i)
            ordered &= l.groups[i].faded ? times[i] == 0 : L.classes[l.groups[i].cls].kind == WorldKind::Terrain ? times[i] >= 1 : times[i] == 1;
        check(ordered && whole > 1 && chunks == l.covering_chunks.size() && was.groups == l.groups && compare(was, l).same == was.items.size(), "each group once, its nearest first");
    }

    // the sun in the place of the colours' key light. What faces the view has the normal 0, 0, -1
    for (const View& w : {v, o, b}) {
        t.sun = {};
        t.frame(r, L.level(), w);
        const std::vector<std::uint8_t> plain = picture();
        t.sun.on = true, t.sun.to_sun = {0.6f, 0, 0.8f}, t.sun.to_key = {0, 0, -1}, t.sun.key_colour = {0.5f, 0.5f, 0.5f}, t.sun.key_away = 0.5f, t.sun.strength = 0.7f;
        t.frame(r, L.level(), w);
        check(same(plain, t.back->ptr, 1) && r.stats().not_drawn == 0, "a sun of no weight: the same picture to a step of 255");
        t.sun.weight = 1, t.sun.to_sun = t.sun.to_key;
        t.frame(r, L.level(), w);
        check(same(plain, t.back->ptr, 1), "a sun where the key light was: the same too");
    }
    t.sun.key_colour = {0.25f, 0.25f, 0.25f}, t.sun.to_sun = {0.8660254f, 0, -0.5f}, t.sun.key_away = 0;
    t.frame(r, L.level(), v);
    show("red, the sun at 60 degrees", px({0, 0, 10}));
    check(is(px({0, 0, 10}), 223, 0, 0, 1) && is(px({-5, -0.5f, 15}), 0, 223, 0, 1), "a sun at a slant: an eighth less");
    t.sun.to_sun = {0, 0, 1}, t.sun.key_away = 0.5f;
    t.frame(r, L.level(), v);
    check(is(px({0, 0, 10}), 159, 0, 0, 1), "a sun behind it: its share off, and what the other side lacks");
    t.sun.weight = 0.5f;
    t.frame(r, L.level(), v);
    check(is(px({0, 0, 10}), 207, 0, 0, 1), "at half its weight");
    t.sun.weight = 1, t.sun.key_away = 0;
    t.frame(r, L.level(), v);
    show("cutout, fringe", px({5.5f, 0.7f, 10}));
    check(is(px({4.5f, 0, 10}), 191, 191, 191, 1) && is(px({5.5f, 0.7f, 10}), 96, 0, 0, 1) && is(px({5.5f, 0, 10}), 96, 96, 0, 1), "a cutout's pixels, both kinds");
    t.sun.key_colour = {0.25f, 0, 0}, t.sun.to_sun = {0, 0, -1}, t.sun.to_key = {0, 0, 1};
    t.frame(r, L.level(), v);
    check(is(px({-5, -0.5f, 15}), 64, 255, 0, 1) && is(px({0.5f, -8, 45}), 64, 0, 255, 1), "light where there was none: a tie, the terrain");
    t.sun.to_sun = {1, 0, 0};
    t.frame(r, L.level(), v);
    show("a far picture from the side", px({-30, 10, 61}));
    check(is(px({-30, 10, 61}), 60, 0, 255, 1) && is(px({-5, -0.5f, 15}), 0, 255, 0, 1), "a far shrub's picture, turned to the eye");
    t.sun.to_sun = {0, 0, 1}, t.sun.to_key = {0, 0, -1};
    t.frame(r, L.level(), b);
    check(is(t.at_point(b, {0, 0, 15}), 64, 255, 0, 1), "from behind: the side that is seen");
    t.frame(r, L.level(), o);
    check(is(low({-5, -0.5f, 15}), 0, 255, 0, 1) && is(low({0, 0, 10}), 191, 0, 0, 1), "the rows from the bottom up");
    {  // its shadows: a colour of 1, half of it the sun's, loses 0.7 of that half
        t.sun = {};
        t.sun.on = true, t.sun.weight = 1, t.sun.strength = 0.7f, t.sun.to_sun = t.sun.to_key = {0, 0, -1}, t.sun.key_colour = {0.5f, 0.5f, 0.5f};
        t.frame(r, L.level(), v);
        const std::vector<std::uint8_t> open = picture();
        const Cascades c(dev, t.sun);
        t.frame(r, L.level(), v);
        check(picture() == open && r.stats().not_drawn == 0, "cascades without their image: nothing hides the sun");
        t.cascades = c.map;
        t.frame(r, L.level(), v);
        show("hidden", px({-0.9f, 0, 10})), show("seen", px({0.9f, 0, 10})), show("at the edge", px({0.95f, 0, 10}));
        check(is(px({-0.9f, 0, 10}), 166, 0, 0, 1) && is(px({0.9f, 0, 10}), 255, 0, 0, 1), "the sun hidden, and seen");
        const std::uint32_t half = px({0.03f, 0, 10});
        check((half & 255) > 195 && (half & 255) < 225, "between them a soft edge");
        check(is(px({-5, -0.5f, 15}), 0, 166, 0, 1) && is(px({4.5f, 0, 10}), 255, 255, 255, 1), "elsewhere in the near cascade");
        check(is(px({0.5f, -8.5f, 45}), 0, 0, 166, 1), "past the near cascade, the far one: the terrain");
        t.sun.weight = 0.5f;
        t.frame(r, L.level(), v);
        check(is(px({-0.9f, 0, 10}), 210, 0, 0, 1), "at half its weight, half the shadow");
        t.sun.weight = 1, t.sun.to_sun = {0, 0, 1}, t.sun.key_away = 0.5f;
        t.frame(r, L.level(), v);
        check(is(px({-0.9f, 0, 10}), 64, 0, 0, 1) && is(px({0.9f, 0, 10}), 64, 0, 0, 1), "turned away from the sun: no shadow on it");
        t.cascades = nullptr;
    }
    t.sun = {};
    t.frame(r, L.level(), v);
    check(is(px({0, 0, 10}), 255, 0, 0), "and none again");
    {  // the point lights, one 4 before the green square, 5 off the middle: half its colour, less by the distance
        t.sun.on = true;
        t.frame(r, L.level(), v);
        const std::vector<std::uint8_t> open = picture();
        t.points = {{{-5, -0.5f, 11}, 8, {1, 0, 0}}};
        t.frame(r, L.level(), v);
        show("under a lamp", px({-5, -0.5f, 15}));
        check(is(px({-5, -0.5f, 15}), 64, 255, 0, 1) && r.stats().not_drawn == 0, "a point light on what faces it");
        check(is(px({0.5f, -8.5f, 45}), 0, 0, 255) && is(px({4.5f, 0, 10}), 255, 255, 255), "not past its reach");
        t.points[0].at.z = 19;
        t.frame(r, L.level(), v);
        check(same(open, t.back->ptr, 1), "nor from behind");
        t.points[0].at.z = 11, t.points[0].aim = {0, 0, 1}, t.points[0].cone = 0.5f;
        t.frame(r, L.level(), v);
        check(is(px({-5, -0.5f, 15}), 64, 255, 0, 1), "aimed at it");
        t.points[0].aim = {1, 0, 0};
        t.frame(r, L.level(), v);
        check(same(open, t.back->ptr, 1), "aimed elsewhere");
        t.points[0].aim = {0, 0, 0}, t.points[0].down = 1;
        t.frame(r, L.level(), v);
        check(is(px({-5, -0.5f, 15}), 0, 255, 0, 1), "a ceiling's, not on what is beside it");
        // a hundred and more: the last counts as the first, and from each view's own tiles
        t.points.assign(kMostPointLights, {{400, 0, 15}, 8, {1, 1, 1}});
        t.points.back() = {{-5, -0.5f, 11}, 8, {1, 0, 0}};
        for (const View& w : {v, o}) {
            t.frame(r, L.level(), w);
            check(is(w.rows_up ? low({-5, -0.5f, 15}) : px({-5, -0.5f, 15}), 64, 255, 0, 1), "the last of them all, the rows from the top and from the bottom");
        }
        View in = v;
        in.eye = {-5, -0.5f, 12};
        t.frame(r, L.level(), in);
        check(is(t.at_point(in, {-5, -0.5f, 15}), 64, 255, 0, 1), "the eye within its reach");
        t.points.clear();
        // what shines by itself, its key light taken off: red's layer is the 3rd, the cutout's the 4th
        t.sun.weight = 1, t.sun.to_key = {0, 0, -1}, t.sun.to_sun = {0, 0, 1}, t.sun.key_colour = {0.5f, 0.5f, 0.5f};
        t.glows.assign(40, {});
        t.frame(r, L.level(), v);
        check(is(px({0, 0, 10}), 128, 0, 0, 1) && is(px({4.5f, 0, 10}), 128, 128, 128, 1), "no glow: as dark as the light leaves it");
        t.glows[3] = {1, 0};
        t.frame(r, L.level(), v);
        check(is(px({0, 0, 10}), 255, 0, 0, 1) && is(px({4.5f, 0, 10}), 128, 128, 128, 1), "a layer that shines, the other not");
        t.glows[3] = {0.75f, 0}, t.glows[4] = {1, 0};
        t.frame(r, L.level(), v);
        check(is(px({0, 0, 10}), 191, 0, 0, 1) && is(px({4.5f, 0, 10}), 255, 255, 255, 1), "each its own");
        t.glows[3] = {1, 1}, t.glows[4] = {1, 1.1f};
        t.frame(r, L.level(), v);
        check(is(px({0, 0, 10}), 191, 0, 0, 1) && is(px({4.5f, 0, 10}), 128, 128, 128, 1), "from a brightness on: at its edge half, under it none");
        t.glows[3] = {0.25f, 0};
        t.frame(r, L.level(), v);
        check(is(px({0, 0, 10}), 128, 0, 0, 1), "never darker than it was");
        t.glows.clear(), t.sun = {};
    }

    const std::uint32_t blue[1] = {kBlue};
    const Relit relit[1] = {{0, blue}};
    t.frame(r, L.level(), v, relit);
    const bool one = is(px({0, 0, 10}), 0, 0, 255);
    t.frame(r, L.level(), v);
    check(one && is(px({0, 0, 10}), 0, 0, 255), "a changed colour, on every slot");
    Moved moved[1] = {{0, L.level().placements[0], L.instances[0].bounds}};
    moved[0].at.pos = moved[0].bounds.centre = {0, 4, 10};
    t.frame(r, L.level(), v, {}, true, {}, moved);
    const bool went = is(px({0, 4, 10}), 0, 0, 255) && !is(px({0, 0, 10}), 0, 0, 255);
    t.frame(r, L.level(), v);
    check(went && is(px({0, 4, 10}), 0, 0, 255) && !is(px({0, 0, 10}), 0, 0, 255), "a thing the game moved, on every slot");
    moved[0] = {0, L.level().placements[0], L.instances[0].bounds};
    t.frame(r, L.level(), v, {}, true, {}, moved);
    check(is(px({0, 4, 10}), 0, 0, 0) && is(px({0, 0, 10}), 0, 0, 255), "and back");
    View f = v;
    f.fog_colour = {1, 1, 1}, f.fog_near = 5, f.fog_far = 15, f.fog_far_clear = 0;
    t.frame(r, L.level(), f);
    show("half in the fog", px({0, 0, 10}));
    check(is(px({0, 0, 10}), 128, 128, 255), "the fog");

    // more than the first list holds, in one frame after a small one
    Made M;
    Mesh q;
    q.part[0] = M.quad(0.01f, 0, Surface::Opaque);
    M.add_class(WorldKind::Shrub, q);
    for (int i = 0; i < 9000; ++i) M.add({static_cast<float>(i % 100) * 0.05f - 2.5f, static_cast<float>(i / 100) * 0.05f - 2.5f, 8}, kWhite, kWhite);
    const WorldMeshes mm{M.vertices, {}, M.indices, M.ranges, M.meshes, tex, {}, M.colours};
    check(r.load(M.level(), mm, error), "another level in its place");
    t.frame(r, M.level(), v);
    check(r.stats().draws == 1 && r.stats().instances == 9000, "nine thousand of one mesh: one draw");

    // the wind, the view along y and z up: posts 2 high standing on their places, the second loose, the third out of the reach
    Made P;
    Mesh post;
    post.part[0] = P.quad(1, 0, Surface::Opaque);
    for (int i = 0; i < 4; ++i) P.vertices[static_cast<std::size_t>(i)].pos = {(i & 1) ? 0.3f : -0.3f, 0, (i & 2) ? 2.0f : 0.0f};
    P.add_class(WorldKind::Shrub, post).sway = 1;
    P.add({-3, 10, 0}, kRed, kRed);
    P.add({0, 30, 0}, kBlue, kBlue);
    P.add_class(WorldKind::Shrub, post).sway = 2;
    P.add({3, 10, 0}, kGreen, kGreen);
    const WorldMeshes pm{P.vertices, {}, P.indices, P.ranges, P.meshes, tex, {}, P.colours};
    check(r.load(P.level(), pm, error), "the posts on the GPU");
    View up;
    up.up = {0, 0, 1}, up.forward = {0, 1, 0}, up.tan_x = 0.6f * kAspect, up.tan_y = 0.6f;
    const auto see = [&](Vec3 p) { return t.at_point(up, p); };
    t.frame(r, P.level(), up);
    check(is(see({-3, 10, 1.9f}), 255, 0, 0) && is(see({3, 10, 1.9f}), 0, 255, 0) && is(see({0, 30, 1.9f}), 0, 0, 255), "no wind: upright");
    Wind wind;
    wind.lean = 1, wind.gust_x = 0.8f, wind.stiff = 0.5f, wind.reach = 20;
    // (at 10.4 of 20 the fade leaves 0.73: the loose one leans by 0.58 a unit of height, the stiff one by 0.29)
    t.frame(r, P.level(), up, {}, true, wind);
    check(is(see({-3, 10, 0.05f}), 255, 0, 0) && is(see({-2.45f, 10, 1.9f}), 255, 0, 0) && is(see({-3.1f, 10, 1.9f}), 0, 0, 0), "a steady wind leans a stiff one from its foot");
    check(is(see({3, 10, 0.05f}), 0, 255, 0) && is(see({4.1f, 10, 1.9f}), 0, 255, 0) && is(see({3.6f, 10, 1.9f}), 0, 0, 0), "and a loose one twice as much");
    check(is(see({0, 30, 1.9f}), 0, 0, 255), "not what is out of its reach");
    wind.lean = 0, wind.flutter = 0.8f;  // (round: to +x at the start; half a turn later, after 128, to -x, and as far along y)
    t.frame(r, P.level(), up, {}, true, wind);
    const bool right = is(see({-2.45f, 10, 1.9f}), 255, 0, 0);
    wind.time = 128;
    t.frame(r, P.level(), up, {}, true, wind);
    check(right && is(see({-3.5f, 10.5f, 1.8f}), 255, 0, 0) && is(see({-2.9f, 10.5f, 1.8f}), 0, 0, 0), "the flutter, there and back");
}

constexpr gpu::ShaderId kObjectVert = 1 + kWorldShaders;
// Models made of squares facing the view (their normal to it: -z)
struct Models {
    std::vector<ObjectVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<Range> ranges;
    std::vector<Mesh> models;
    Mesh::Span quad(float half, Surface s, std::uint32_t colour, std::uint32_t layer = 0, float z = 0, std::uint32_t joints = 0, std::uint32_t weights = 0, float at_x = 0) {
        const auto v0 = static_cast<std::int32_t>(vertices.size());
        const auto i0 = static_cast<std::uint32_t>(indices.size());
        for (int i = 0; i < 4; ++i) {
            ObjectVertex v;
            v.pos = {at_x + ((i & 1) ? half : -half), (i & 2) ? half : -half, z};
            v.normal = 0x00810000u;  // (-127 in z)
            v.u = (i & 1) ? 1.0f : 0.0f, v.v = (i & 2) ? 1.0f : 0.0f;
            v.colour = colour, v.layer = layer, v.joints = joints, v.weights = weights;
            vertices.push_back(v);
        }
        for (std::uint32_t k : {0u, 1u, 3u, 0u, 3u, 2u}) indices.push_back(k);
        ranges.push_back({i0, 6, v0, 0, s, true});
        return {static_cast<std::uint32_t>(ranges.size()) - 1, 1};
    }
};
Object object(std::uint32_t model, Vec3 at) {
    Object o;
    o.model = model;
    o.place.pos = at;
    o.bounds = {at, 3};
    return o;
}

void objects(gpu::Device& dev) {
    Bench t(dev, W, H);
    Models M;
    Mesh plain, far, bent, tinted, cut, box, lamp, turned;
    plain.part[0] = M.quad(1, Surface::Opaque, kWhite);
    far.part[0] = M.quad(1, Surface::Opaque, kRed);
    far.part[1] = M.quad(1, Surface::Opaque, kBlue);
    bent.part[0] = M.quad(0.5f, Surface::Opaque, kWhite, 0, 0, 0x000100u, 0);                    // joint 0 alone
    bent.part[0].count += M.quad(0.5f, Surface::Opaque, kWhite, 0, 0, 0x000100u, 0x00008000u).count;  // half 0, half 1
    tinted.part[0] = M.quad(1, Surface::Opaque, kWhite, kTinted);
    cut.part[0] = M.quad(1, Surface::Cutout, kWhite, 1);
    box.part[0] = M.quad(1, Surface::Opaque, kRed, 0, 0);       // its front, then its back
    box.part[0].count += M.quad(1, Surface::Opaque, kGreen, 0, 1).count;
    lamp.part[0] = M.quad(1, Surface::Cutout, kWhite, 1, -0.5f);  // its beam, then the glass behind it
    lamp.part[0].count += M.quad(1, Surface::Opaque, kGreen, 0, 0).count;
    turned.part[0] = M.quad(1, Surface::Opaque, kGreen, 0, 1);  // its back, then its front, then a cutout's behind both
    turned.part[0].count += M.quad(1, Surface::Cutout, kRed, 0, 0).count + M.quad(1, Surface::Cutout, kBlue, 0, 2).count;
    M.models = {plain, far, bent, tinted, cut, box, lamp, turned};
    const Texture tex[1] = {{t.tex, {}, 0}};
    ObjectRenderer r(dev, 1, kObjectVert, 2);
    std::string error;
    check(r.load({M.vertices, M.indices, M.ranges, M.models, tex}, error), "the models on the GPU");

    std::vector<Placement> joints(4);
    joints[2].pos = {0, 2, 0};   // the second object's first joint: 2 up
    joints[3].pos = {4, 2, 0};   // its second: and 4 to the right
    std::vector<Object> o;
    o.push_back(object(0, {0, 0, 10}));
    o[0].ambient = {0.25f, 0.25f, 0.25f};
    o[0].lights[0] = {{0, 0, -1}, {0.5f, 0, 0}};   // in its face
    o[0].lights[1] = {{0, 0, 1}, {0, 0.5f, 0}, 0.5f};  // behind it: half of it wraps
    o.push_back(object(1, {-5, 0, 12}));
    o[1].far_model = 20;
    o.push_back(object(1, {-12, 8, 30}));
    o[2].far_model = 20;
    o.push_back(object(2, {0, 2, 15}));
    o[3].first_joint = 2, o[3].joint_count = 2;
    o.push_back(object(3, {4, -3, 12}));
    o[4].tint = kGreen;
    o.push_back(object(5, {4, 0, 10}));
    o[5].opacity = 0.5f;
    o.push_back(object(0, {5.6f, 0, 14}));            // behind it
    o.push_back(object(0, {0, 0, 100}));
    o[7].distance = 50;
    View v;
    v.tan_y = 0.6f, v.tan_x = 0.6f * kAspect;
    const auto px = [&](Vec3 p) { return t.at_point(v, p); };
    t.objects(r, o, joints, {&v, 1});
    show("lit from the front, and half from behind", px({0, 0, 10}));
    check(is(px({0, 0, 10}), 191, 128, 64), "the lights, the ambient one, the wrap");
    check(is(px({-5, 0, 12}), 255, 0, 0) && is(px({-12, 8, 30}), 0, 0, 255), "near and far models");
    check(is(px({0, 4, 15}), 255, 255, 255) && is(px({2, 4, 15}), 255, 255, 255) && is(px({4, 4, 15}), 0, 0, 0) && is(px({0, 2.2f, 15}), 0, 0, 0), "the joints, alone and mixed");
    check(is(px({4, -3, 12}), 0, 255, 0), "a tinted part");
    show("half red over white", px({4, 0, 10}));
    check(is(px({4, 0, 10}), 255, 128, 128), "a fading object hides its own far side, not what is behind it");
    ObjectList list;
    cull_objects(o, v, list);
    check(list.items.size() == 7 && list.groups.size() == 6 && list.groups.back().mixed, "past its distance: not in the list; the fading one last");
    check(r.stats().not_drawn == 0 && r.stats().instances == 9, "each once");

    std::vector<Object> shells{object(0, {0, 0, 10}), object(0, {0, 0, 12}), object(0, {0, 0, 11}), object(0, {0, 0, 9})};
    for (int i = 0; i < 3; ++i) shells[static_cast<std::size_t>(i)].opacity = 0.5f;
    cull_objects(shells, v, list);
    check(list.items == std::vector<std::uint32_t>{3, 1, 2, 0}, "the mixed ones far to near, after the others");
    cull_objects(shells, v, list, MixedOrder::Given);
    check(list.items == std::vector<std::uint32_t>{3, 0, 1, 2}, "the mixed ones as they are given, after the others");
    // a shell drawn before what is in it
    std::vector<Object> nested{object(3, {0, 0, 9}), object(3, {0, 0, 10})};
    nested[0].tint = kRed, nested[1].tint = kGreen;
    for (Object& k : nested) k.opacity = 0.5f;
    t.objects(r, nested, {}, {&v, 1}, true, MixedOrder::Given);
    check(is(px({0, 0, 10}), 128, 0, 0), "a shell that hides what is in it");
    nested[0].flags = kObjectHidesNothing;
    t.objects(r, nested, {}, {&v, 1}, true, MixedOrder::Given);
    check(is(px({0, 0, 10}), 64, 128, 0), "a shell that hides nothing");

    // a fading object whose far side is drawn first
    std::vector<Object> fading{object(0, {0, 0, 14}), object(7, {0, 0, 10})};
    fading[1].opacity = 0.5f;
    t.objects(r, fading, {}, {&v, 1});
    show("a fading object, its back first", px({0, 0, 10}));
    check(is(px({0, 0, 10}), 255, 128, 128) && r.stats().not_drawn == 0, "a fading object is one layer, whatever its parts' order");

    // .. and hides from its own opacity on: a quarter there
    std::vector<Object> thin{object(4, {0, 0, 9}), object(0, {0, 0, 10})};
    for (Object& k : thin) k.opacity = 0.5f;
    t.objects(r, thin, {}, {&v, 1}, true, MixedOrder::Given);
    check(is(px({0.6f, 0, 10}), 64, 0, 0), "a fading cutout that hides from a sixteenth on");
    thin[0].covers_from = 0.3f;
    t.objects(r, thin, {}, {&v, 1}, true, MixedOrder::Given);
    show("one that hides from 0.3 on", px({0.6f, 0, 10}));
    check(is(px({0.6f, 0, 10}), 160, 128, 128), "one that hides from 0.3 on");

    // a beam over its lamp's glass, and the glass drawn after it
    std::vector<Object> lamps{object(6, {0, 0, 10})};
    t.objects(r, lamps, {}, {&v, 1});
    const bool over = !is(px({0.5f, 0.6f, 10}), 0, 255, 0) && !is(px({-0.5f, 0, 10}), 0, 255, 0);
    lamps[0].flags = kObjectInOrder;
    t.objects(r, lamps, {}, {&v, 1});
    show("in order", px({0.5f, 0.6f, 10}));
    check(over && is(px({0.5f, 0.6f, 10}), 0, 255, 0) && !is(px({-0.5f, 0, 10}), 0, 255, 0) && r.stats().not_drawn == 0,
          "parts in their order: one that covers hides what was mixed before it, not what covers nearer");

    // an object of one view alone, in a frame of two
    View w[2] = {v, v};
    w[1].id = static_cast<rac::ViewId>(1);
    for (Object& k : o) k.views = 1;
    o[0].views = 2;
    t.objects(r, o, joints, w);
    check(is(px({0, 0, 10}), 191, 128, 64) && is(px({-5, 0, 12}), 255, 0, 0) && r.stats().instances == 9, "two views, one frame's objects");
    View f = v;
    f.fog_colour = {0, 0, 1}, f.fog_near = 2, f.fog_far = 22, f.fog_far_clear = 0;
    for (Object& k : o) k.views = 0xff;
    t.objects(r, o, joints, {&f, 1});
    check(is(px({-5, 0, 12}), 128, 0, 128), "the fog");

    // the enhanced lighting's sun hides an object's first light, not its others nor a tint
    t.objects(r, o, joints, {&v, 1});
    const std::vector<std::uint8_t> unlit(t.back->ptr, t.back->ptr + t.back->size);
    t.sun.on = true, t.sun.strength = 0.7f, t.sun.to_sun = t.sun.to_key = {0, 0, -1};
    const Cascades c(dev, t.sun);
    t.cascades = c.map;
    t.objects(r, o, joints, {&v, 1});
    check(same(unlit, t.back->ptr, 1) && r.stats().not_drawn == 0, "a sun of no weight: the same objects to a step of 255");
    t.sun.weight = 1;
    std::vector<Object> sunny;
    for (const Vec3& at : {Vec3{-3, 0, 12}, Vec3{3, 0, 12}, Vec3{7.04f, 3, 14}, Vec3{-3, -4, 12}, Vec3{-3, 4, 12}}) {
        sunny.push_back(object(0, at));
        sunny.back().ambient = {0.25f, 0.25f, 0.25f};
        sunny.back().lights[0] = {{0, 0, -1}, {0.5f, 0.5f, 0.5f}};
        sunny.back().lights[1] = {{0, 0, -1}, {0, 0, 0.25f}};
    }
    sunny[3].model = 3, sunny[3].tint = kGreen, sunny[4].model = 4;
    t.objects(r, sunny, {}, {&v, 1});
    show("an object in the shadow", px({-3, 0, 12}));
    show("between two cascades", px({7.04f, 3, 14}));
    check(is(px({-3, 0, 12}), 102, 102, 166, 1) && is(px({3, 0, 12}), 191, 191, 255, 1), "an object hidden from the sun, and one it sees");
    check(is(px({7.04f, 3, 14}), 147, 147, 210, 6), "between the two cascades, some of each");
    check(is(px({-3, -4, 12}), 0, 255, 0, 1), "a tint has no shadow");
    check(is(px({-3.5f, 4, 12}), 102, 102, 166, 1) && is(px({-2.5f, 4, 12}), 51, 0, 0, 1), "a cutout's pixels, both kinds");
    check(r.stats().not_drawn == 0, "none left out");
    // a point light, over the shadow; not where the objects have it among their own
    t.points = {{{-3, 0, 8}, 8, {0, 0.5f, 0}}};
    t.objects(r, sunny, {}, {&v, 1});
    show("a lamp in the shadow", px({-3, 0, 12}));
    check(is(px({-3, 0, 12}), 102, 134, 166, 1), "a point light on an object in the shadow");
    t.points[0].on_objects = false;
    t.objects(r, sunny, {}, {&v, 1});
    check(is(px({-3, 0, 12}), 102, 102, 166, 1), "one the objects have already");
    t.points.clear();
    t.glows = {{1, 0}};
    t.objects(r, sunny, {}, {&v, 1});
    check(is(px({-3, 0, 12}), 191, 191, 255, 1), "an object that shines, in the shadow");
    // what they are made of, by hand: a white square, half of its light the sun's, under a blue sky
    t.sun.strength = 1, t.sun.sky = {0, 0, 1}, t.sun.key_colour = {0.5f, 0.5f, 0.5f};
    std::vector<Object> made{object(0, {0, 0, 10}), object(0, {-3, 0, 12})};
    for (Object& k : made) k.ambient = {0.5f, 0.5f, 0.5f}, k.lights[0] = {{0, 0, -1}, {0.5f, 0.5f, 0.5f}};
    t.glows = {{0, 0, Material::Metal, 1, 1}};
    t.objects(r, made, {}, {&v, 1});
    show("metal in the shadow", px({-3, 0, 12}));
    check(is(px({-3, 0, 12}), 96, 96, 99, 1), "metal in the shadow: no highlight, less of the sky");
    t.cascades = nullptr;
    const auto of = [&](const Glow& g) { return t.glows = {g}, t.objects(r, made, {}, {&v, 1}), px({0, 0, 10}); };
    const std::uint32_t metal = of({0, 0, Material::Metal, 1, 1});
    show("metal", metal);
    check(is(metal, 230, 230, 249, 1), "brushed metal: the sun's highlight, the sky under it");
    t.points = {{{0, 0, 6}, 8, {0, 1, 0}}};
    t.points[0].on_objects = false;
    check(is(of({0, 0, Material::Metal, 1, 1}), 230, 235, 249, 1) && is(of({}), 255, 255, 255, 1), "a lamp the objects have already shines on their metal alone");
    t.points.clear();
    const std::uint32_t wet = of({0, 0, Material::Wet, 1, 1}), mud = of({0, 0, Material::Mud, 1, 0});
    show("wet", wet), show("mud", mud);
    check(is(wet, 155, 155, 157, 1) && is(mud, 208, 208, 209, 1), "wet, and mud");
    check(is(of({0.95f, 0, Material::Wet, 1, 1}), 242, 242, 242, 1), "one that shines too");
    t.sun.to_sun = {0, 0, 1};
    check(is(of({0, 0, Material::Lava, 0.9f, 0}), 230, 230, 230, 1) && is(of({0, 0, Material::Lava, 0.5f, 0}), 217, 217, 217, 1) && is(of({0, 0, Material::Lava, 0.9f, 0, 1.1f}), 217, 217, 217, 1),
          "lava, brighter than its light or not, and from a brightness on");
    check(r.stats().not_drawn == 0, "none of them left out");
    t.glows.clear();
    t.sun = {}, t.cascades = nullptr;

    // a crowd of one model: one draw, whatever was drawn before
    std::vector<Object> many;
    for (int i = 0; i < 6000; ++i) many.push_back(object(0, {static_cast<float>(i % 100) * 0.1f - 5, static_cast<float>(i / 100) * 0.1f - 3, 20}));
    t.objects(r, many, {}, {&v, 1});
    check(r.stats().draws == 1 && r.stats().instances == 6000 && is(px({0, 0, 20}), 255, 255, 255), "six thousand of one model: one draw");
}

double g_ms = 0;
int g_n = 0;
// A heavy made-up level at the size of the widest window: the GPU's and the CPU's time
// The sun behind the eye, a wall at depth 60, and what stands between them: each one's shadow on it, drawn and then received
void casting(gpu::Device& dev) {
    Bench t(dev, W, H);
    Made L;
    Mesh wall, thing, cut, glass, ground;
    wall.part[0] = wall.part[1] = wall.part[2] = L.quad(34, 0, Surface::Opaque);
    thing.part[0] = L.quad(1, 0, Surface::Opaque);
    cut.part[0] = L.quad(1, 1, Surface::Cutout);
    glass.part[0] = L.quad(1, 0, Surface::Blend);
    L.add_class(WorldKind::Tie, wall);
    L.add({0, 0, 60}, kWhite, kWhite);
    L.instances.back().bounds.radius = 60;
    L.add_class(WorldKind::Shrub, thing);
    L.add({3, 0, 10}, kWhite, kWhite);
    L.add({0, 5, -10}, kWhite, kWhite);  // behind the eye
    L.add_class(WorldKind::Shrub, cut);
    L.add({-3, 0, 10}, kWhite, kWhite);
    L.add_class(WorldKind::Shrub, glass);
    L.add({-3, 5, 10}, kWhite, kWhite);
    {  // a chunk whose vertices are halfway to others 4 higher: drawn round (0, -8), not (0, -10)
        const auto i0 = static_cast<std::uint32_t>(L.indices.size());
        for (std::uint32_t d = 0; d < 2; ++d)
            for (std::uint32_t i = 0; i < 4; ++i) {
                TerrainVertex q;
                q.pos = {(i & 1) ? 1.0f : -1.0f, -10 + ((i & 2) ? 1.0f : -1.0f) + 4 * static_cast<float>(d), 30};
                q.detail = 2 * d, q.parents[0] = q.parents[1] = 4 + i;
                L.terrain.push_back(q);
            }
        for (std::uint32_t k : {0u, 1u, 3u, 0u, 3u, 2u}) L.indices.push_back(k);
        L.ranges.push_back({i0, 6, 0, 0, Surface::Opaque, true});
        ground.part[0] = {static_cast<std::uint32_t>(L.ranges.size()) - 1, 1};
    }
    L.add_class(WorldKind::Terrain, ground);
    L.add({0, 0, 0}, kWhite, kWhite);
    L.instances.back().bounds = {{0, -9, 30}, 2};
    L.boxes.push_back({});
    for (int i = 0; i < 8; ++i) L.boxes[0].corner[i] = {(i & 1) ? 1.0f : -1.0f, (i & 2) ? -5.0f : -11.0f, (i & 4) ? 30.1f : 29.9f};
    const Texture tex[1] = {{t.tex, {}, 3}};
    WorldRenderer r(dev, 1, 2);
    Models M;
    Mesh plain;
    plain.part[0] = M.quad(1, Surface::Opaque, kWhite);
    M.models = {plain};
    ObjectRenderer q(dev, 1, kObjectVert, 2);
    std::string error;
    const WorldMeshes m{L.vertices, L.terrain, L.indices, L.ranges, L.meshes, tex, L.stand_ins, L.colours};
    check(r.load(L.level(), m, error) && q.load({M.vertices, M.indices, M.ranges, M.models, tex}, error), "what casts on the GPU");
    const std::vector<Object> o{object(0, {3, 5, 10})};

    constexpr std::uint32_t kSide = 1024;
    gpu::Image* map = dev.make_image(gpu::ImageKind::DepthLayers, kSide, kSide, 2, 1);
    View v;
    v.tan_y = 0.6f, v.tan_x = 0.6f * kAspect;
    CastView c;
    c.at = {0, 0, 30}, c.to_sun = {0, 0, -1}, c.side = 40, c.towards = 60, c.away = 40;
    t.sun.on = true, t.sun.weight = 1, t.sun.strength = 0.7f, t.sun.to_sun = t.sun.to_key = {0, 0, -1}, t.sun.key_colour = {0.5f, 0.5f, 0.5f};
    DrawList seen, cast;
    ObjectList things;
    const auto frame = [&](std::uint32_t layer) {
        t.sun.cascade_count = layer + 1;
        for (std::uint32_t k = 0; k <= layer; ++k) t.sun.cascades[k] = cascade_of(c, static_cast<float>(kSide));
        if (layer == 1) t.sun.cascades[0].to_map[12] = 9;  // (nothing is in the first one)
        dev.wait_slot(t.at);
        dev.begin_slot(t.at);
        r.begin_frame(t.at, {});
        check(q.begin_frame(t.at, o, {}), "the objects' frame");
        cull_casters(L.level(), v, c, cast);
        cull_casters(o, v, c, things);
        const float one = 1, none = 0, black[4] = {0, 0, 0, 1};
        check(dev.begin_depth(map, layer, &one), "a map's layer drawn into");
        check(r.cast(c, v, cast, kCastFirst) && q.cast(c, v, things, kCastFirst), "cast");
        dev.end_rendering();
        dev.sample(map);
        r.set_light(t.sun, kLitFirst, map);
        cull_world(L.level(), v, seen);
        dev.begin_rendering(t.target, t.depth, black, &none);
        if (!r.draw(v, seen)) check(false, "draw");
        dev.end_rendering();
        dev.read_image(t.target, t.back, 0);
        dev.submit_slot(t.at);
        dev.wait_slot(t.at);
        t.at ^= 1;
    };
    const auto dark = [&](float x, float y) { return is(t.at_point(v, {x, y, 60}), 166, 166, 166, 1); };
    const auto open = [&](float x, float y) { return is(t.at_point(v, {x, y, 60}), 255, 255, 255, 1); };
    for (std::uint32_t layer : {0u, 1u}) {
        frame(layer);
        check(r.stats().not_drawn == 0 && q.stats().not_drawn == 0, "nothing left out");
        check(dark(3, 0) && open(5, 0) && open(3, 2.5f), "a thing's shadow, where it is");
        check(dark(0, 5), "that of one behind the eye");
        check(dark(-3.5f, 0) && open(-2.5f, 0), "a cutout's: what covers alone");
        check(open(-3, 5), "none of what only mixes");
        check(dark(3, 5), "an object's");
        check(dark(0, -8) && open(0, -10.5f), "the terrain's, its vertices as they are drawn");
        check(is(t.at_point(v, {3, 0, 10}), 255, 255, 255, 1) && is(t.at_point(v, {0, -8, 30}), 255, 255, 255, 1) && open(20, 10), "none on what casts it");
    }
    dev.wait_idle();
    dev.destroy(map);
}

void bench(gpu::Device& dev) {
    constexpr std::uint32_t w = 5120, h = 1440;
    Bench t(dev, w, h);
    Made L;
    crowd_level(L);
    const Texture tex[1] = {{t.tex, {}}};
    WorldRenderer r(dev, 1, 2);
    std::string error;
    const WorldMeshes m{L.vertices, L.terrain, L.indices, L.ranges, L.meshes, tex, L.stand_ins, L.colours};
    if (!r.load(L.level(), m, error)) return check(false, "the bench's level");
    View v;
    v.tan_y = 0.5f, v.tan_x = 0.5f * static_cast<float>(w) / static_cast<float>(h);
    dev.set_gpu_time([](void*, int, const char*, double b, double e, double) { g_ms += e - b, ++g_n; }, nullptr);
    double cpu = 0;
    for (int i = 0; i < 120; ++i) {
        const auto a = std::chrono::steady_clock::now();
        DrawList l;
        cull_world(L.level(), v, l);
        cpu += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
        t.frame(r, L.level(), v, {}, false);
    }
    dev.wait_idle();
    dev.wait_slot(0), dev.wait_slot(1);
    std::printf("[world] bench %ux%u: %u draws, %u instances, %llu triangles; GPU %.2f ms a frame (%d frames), the culling %.3f ms\n", w, h, r.stats().draws,
                r.stats().instances, static_cast<unsigned long long>(r.stats().triangles), g_n > 0 ? g_ms / g_n : 0.0, g_n, cpu / 120);
    dev.set_gpu_time(nullptr, nullptr);
}
}  // namespace

constexpr gpu::ShaderId kShadowFirst = 40;

// A box's faces, as an eye at the origin looking along z sees them: those that show it their outside to `front`, the others to `back`
void box(std::vector<Vec3>& front, std::vector<Vec3>& back, float x0, float x1, float y0, float y1, float z0, float z1) {
    const auto quad = [&](bool faces_eye, Vec3 a, Vec3 b, Vec3 c, Vec3 d) {
        auto& to = faces_eye ? front : back;
        to.insert(to.end(), {a, b, c, a, c, d});
    };
    quad(z0 > 0, {x0, y0, z0}, {x1, y0, z0}, {x1, y1, z0}, {x0, y1, z0});
    quad(false, {x0, y0, z1}, {x0, y1, z1}, {x1, y1, z1}, {x1, y0, z1});
    quad(x0 > 0, {x0, y0, z0}, {x0, y1, z0}, {x0, y1, z1}, {x0, y0, z1});
    quad(x1 < 0, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1});
    quad(y0 > 0, {x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1});
    quad(y1 < 0, {x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1});
}

// A white wall at depth 30 and the shadows on it, with each way of the depth
void shadows(gpu::Device& dev) {
    if (!dev.caps().stencil) return std::printf("[world] no stencil: the shadows not looked at\n"), void();
    Bench t(dev, W, H);
    gpu::Image* ds = dev.make_image(gpu::ImageKind::DepthStencil, W, H, 1, 1);
    if (ds == nullptr) return check(false, "a depth with a stencil");
    {
        Made L;
        Mesh wall;
        wall.part[0] = L.quad(40, 0, Surface::Opaque);
        L.add_class(WorldKind::Shrub, wall);
        L.add({0, 0, 30}, kWhite, kWhite);
        L.instances.back().bounds = {{0, 0, 30}, 60};
        WorldRenderer world(dev, 1, 2);
        ShadowRenderer r(dev, kShadowFirst, 2);
        std::string error;
        const Texture tex{t.tex, {0, 0, 1, 1}};
        if (!world.load(L.level(), {L.vertices, L.terrain, L.indices, L.ranges, L.meshes, {&tex, 1}, {}, L.colours}, error)) return check(false, error.c_str());
        std::vector<Vec3> front, back;
        box(front, back, -2, 2, -2, 2, 20, 40);    // the wall passes through it,
        box(front, back, 0, 4, -2, 2, 25, 35);     // and through this one, half of it in the other
        box(front, back, -12, -8, -2, 2, 10, 20);  // all in front of the wall: nothing of it inside
        box(front, back, -2, 2, 6, 10, 32, 40);    // all behind
        for (const bool reversed : {true, false}) {
            View v;
            v.right = {1, 0, 0}, v.up = {0, -1, 0}, v.forward = {0, 0, 1};
            v.tan_x = kAspect, v.tan_y = 1;
            if (!reversed) v.depth = {false, 1000.0f / 999.9f, -0.1f * 1000.0f / 999.9f};
            for (int slot = 0; slot < 2; ++slot) {  // (the second time with another strength: what the first left does not count)
                DrawList list;
                cull_world(L.level(), v, list);
                dev.wait_slot(slot);
                dev.begin_slot(slot);
                world.begin_frame(slot, {});
                if (!r.begin_frame(slot, {front, back, {0, 0, 0}, slot == 0 ? 0.5f : 0.25f})) check(false, "begin_frame");
                const float clear[4] = {0, 0, 0, 1}, far = reversed ? 0.0f : 1.0f;
                dev.begin_rendering(t.target, ds, clear, &far);
                dev.set_viewport(0, 0, static_cast<float>(W), static_cast<float>(H), 0, 1);
                dev.set_scissor({0, 0, W, H});
                if (!world.draw(v, list) || !r.draw(v, {0, 0, W, H})) check(false, "draw");
                dev.end_rendering();
                dev.read_image(t.target, t.back, 0);
                dev.submit_slot(slot);
                dev.wait_slot(slot);
                const int dark = slot == 0 ? 128 : 191;
                const auto at = [&](float x, float y) { return t.at_point(v, {x, y, 30}); };
                check(is(at(-1, 0), dark, dark, dark) && is(at(3, 0), dark, dark, dark), "a shadow darkens what is inside its volume");
                check(is(at(1, 0), dark, dark, dark), "two over each other darken once");
                check(is(at(-20, 0), 255, 255, 255) && is(at(0, 8), 255, 255, 255) && is(at(8, 8), 255, 255, 255), "a volume in front, one behind: no shadow");
            }
        }
        dev.wait_idle();
    }
    {  // a rendering without a stencil: refused, not drawn wrong
        ShadowRenderer r(dev, kShadowFirst, 1);
        const Vec3 tri[3] = {{0, 0, 5}, {1, 0, 5}, {0, 1, 5}};
        dev.wait_slot(0);
        dev.begin_slot(0);
        r.begin_frame(0, {tri, {}, {0, 0, 0}, 0.5f});
        const float clear[4] = {0, 0, 0, 1}, far = 0.0f;
        dev.begin_rendering(t.target, t.depth, clear, &far);
        check(!r.draw(View{}, {0, 0, W, H}), "a rendering without a stencil is refused");
        dev.end_rendering();
        dev.submit_slot(0);
        dev.wait_slot(0);
    }
    {  // the objects' pixels marked: what is seen of them, not what another hides, nor those drawn without
        Models M;
        Mesh white, green;
        white.part[0] = M.quad(1, Surface::Opaque, kWhite);
        green.part[0] = M.quad(1, Surface::Opaque, kGreen);
        M.models = {white, green};
        const Texture tex[1] = {{t.tex, {}, 0}};
        ObjectRenderer r(dev, 1, kObjectVert, 2);
        std::string error;
        if (!r.load({M.vertices, M.indices, M.ranges, M.models, tex}, error)) return check(false, error.c_str());
        const std::vector<Object> o{object(0, {-4, 0, 10}), object(0, {0, 0, 12}), object(1, {0, 0, 10}), object(1, {4, 0, 10})};
        View v;
        v.right = {1, 0, 0}, v.up = {0, -1, 0}, v.forward = {0, 0, 1};
        v.tan_x = kAspect, v.tan_y = 1;
        dev.wait_slot(0);
        dev.begin_slot(0);
        r.begin_frame(0, o, {});
        const float clear[4] = {0, 0, 0, 1}, far = 0.0f;
        dev.begin_rendering(t.target, ds, clear, &far);
        dev.set_viewport(0, 0, static_cast<float>(W), static_cast<float>(H), 0, 1);
        dev.set_scissor({0, 0, W, H});
        dev.clear_stencil({0, 0, W, H});
        for (const std::uint32_t model : {1u, 0u}) {  // (the green ones first, without)
            ObjectList list;
            cull_objects(o, v, list);
            std::erase_if(list.groups, [&](const ObjectGroup& g) { return g.model != model; });
            if (!r.draw(v, list, model == 0)) check(false, "draw");
        }
        struct {
            float clip[16], colour[4];
        } blue{{}, {0, 0, 1, 1}};
        gpu::Bindings b;
        b.push_size = sizeof blue;
        std::memcpy(b.push, &blue, sizeof blue);
        gpu::PipeKey key;
        key.vs = kShadowFirst + kShadowCoverVert, key.fs = kShadowFirst + kShadowFrag;
        key.stencil = gpu::kStencilInside;
        check(dev.draw(key, b, 0, 3), "the marks read");
        dev.end_rendering();
        dev.read_image(t.target, t.back, 0);
        dev.submit_slot(0);
        dev.wait_slot(0);
        const auto at = [&](float x, float z) { return t.at_point(v, {x, 0, z}); };
        check(is(at(-4, 10), 0, 0, 255), "an object's pixels are marked");
        check(is(at(0, 10), 0, 255, 0), "not where another hides it");
        check(is(at(4, 10), 0, 255, 0) && is(at(-8, 10), 0, 0, 0), "nor another's, nor what is empty");
        dev.wait_idle();
    }
    dev.destroy(ds);
}

constexpr gpu::ShaderId kSkyFirst = kShadowFirst + kShadowShaders;

// A picture another one uses: cleared to nothing, in the colours as they are whatever the light, nothing of what is under a plane
void mirrored(gpu::Device& dev) {
    Bench t(dev, W, H);
    Made L;
    const auto add_one = [&](WorldKind k, std::uint32_t layer, Surface s, bool two_sided, Vec3 at, std::uint32_t colour) {
        Mesh m;
        m.part[0] = L.quad(1, layer, s);
        L.ranges.back().two_sided = two_sided;
        L.add_class(k, m);
        L.add(at, colour, colour);
    };
    add_one(WorldKind::Tie, 0, Surface::Opaque, true, {0, 0, 10}, kRed);
    add_one(WorldKind::Shrub, 1, Surface::Cutout, true, {4, 0, 10}, kWhite);
    add_one(WorldKind::Shrub, 0, Surface::Blend, true, {-4, 0, 10}, 0x40000080u);
    const auto turn_over = [](std::vector<std::uint32_t>& idx) { std::swap(idx[idx.size() - 1], idx[idx.size() - 2]), std::swap(idx[idx.size() - 4], idx[idx.size() - 5]); };
    add_one(WorldKind::Tie, 0, Surface::Opaque, false, {2, 0, 10}, kGreen);  // its back to the eye
    add_one(WorldKind::Tie, 0, Surface::Opaque, false, {7, 0, 10}, kGreen);
    turn_over(L.indices);
    add_one(WorldKind::Tie, 0, Surface::Opaque, true, {0, -5, 10}, kRed);  // all of it under the plane
    Mesh far, ground;
    far.part[3] = L.quad(1, 0, Surface::Opaque);
    for (int i = 0; i < 4; ++i) L.vertices[L.vertices.size() - 4 + static_cast<std::size_t>(i)].pos = {0, (i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : -1.0f};
    L.add_class(WorldKind::Shrub, far).has_far = true;
    L.add({-15, 0, 60}, kRed, kRed);
    L.instances.back().bounds.radius = 3;
    L.stand_ins.resize(L.instances.size());
    L.stand_ins.back() = {4, 4, kBlue, 0};
    const auto i0 = static_cast<std::uint32_t>(L.indices.size());
    for (int i = 0; i < 4; ++i) {
        TerrainVertex q;
        q.pos = {-8 + ((i & 1) ? 1.0f : -1.0f), (i & 2) ? 1.0f : -1.0f, 10};
        q.detail = 2;
        L.terrain.push_back(q);
    }
    for (std::uint32_t k : {0u, 1u, 3u, 0u, 3u, 2u}) L.indices.push_back(k);
    L.ranges.push_back({i0, 6, 0, 0, Surface::Opaque, true});
    ground.part[0] = {static_cast<std::uint32_t>(L.ranges.size()) - 1, 1};
    L.add_class(WorldKind::Terrain, ground);
    L.add({0, 0, 0}, kBlue, kBlue);
    L.instances.back().bounds = {{-8, 0, 10}, 2};
    L.boxes.push_back({});
    for (int i = 0; i < 8; ++i) L.boxes[0].corner[i] = {(i & 1) ? -7.0f : -9.0f, (i & 2) ? 1.0f : -1.0f, (i & 4) ? 10.1f : 9.9f};
    Models M;
    Mesh plain, one;
    plain.part[0] = M.quad(1, Surface::Opaque, kWhite);
    one.part[0] = M.quad(1, Surface::Opaque, kGreen);
    M.ranges.back().two_sided = false;
    turn_over(M.indices);
    M.models = {plain, one};
    std::vector<Object> o;
    o.push_back(object(0, {0, 4, 10}));  // (above the plane, and half of it)
    o.push_back(object(0, {10, 0, 10}));
    o.push_back(object(1, {4, 4, 10}));
    o.push_back(object(0, {-4, 4, 10}));
    o[3].opacity = 0.5f;
    for (Object& k : o) k.ambient = {1, 1, 1};

    WorldRenderer world(dev, 1, 2);
    ObjectRenderer things(dev, 1, kObjectVert, 2);
    SkyRenderer sky(dev, kSkyFirst, 2);
    std::string error;
    const Texture tex[1] = {{t.tex, {}, 0}};
    check(world.load(L.level(), {L.vertices, L.terrain, L.indices, L.ranges, L.meshes, tex, L.stand_ins, L.colours}, error) &&
              things.load({M.vertices, M.indices, M.ranges, M.models, tex}, error),
          "the mirror's level on the GPU");
    const SkyVertex shell[] = {{{-9, 0.52f, 1}, ~0u, 0, 0}, {{9, 0.52f, 1}, ~0u, 0, 0}, {{-9, 0.9f, 1}, ~0u, 0, 0}, {{9, 0.9f, 1}, ~0u, 0, 0}};  // (only high up)
    const std::uint32_t idx[] = {0, 1, 2, 2, 1, 3};
    const SkyRange range[] = {{0, 6, -1}};
    const SkyMeshes::Shell shells[] = {{0, 1}};
    check(sky.load({shell, idx, range, shells, tex}, error), "its sky");
    SkyPart part;
    part.shell = 0;

    SunLight sun;
    sun.on = true, sun.key_colour = {0.25f, 0.25f, 0.25f}, sun.to_key = {0, 0, -1}, sun.to_sun = {0, 0, 1}, sun.key_away = 0.5f, sun.weight = 1;
    std::uint32_t tested = 0;
    const auto picture = [&](const View& v) {
        DrawList list;
        ObjectList seen;
        cull_world(L.level(), v, list);
        cull_objects(o, v, seen, MixedOrder::FarToNear);
        tested = list.visible;
        dev.wait_slot(t.at);
        dev.begin_slot(t.at);
        world.begin_frame(t.at, {});
        check(things.begin_frame(t.at, o, {}) && sky.begin_frame(t.at, {{&part, 1}, {}}), "the mirror's frame");
        world.set_light(sun, kLitFirst, nullptr), things.set_light(sun, kLitFirst, nullptr);
        const float clear[4] = {0, 0, 0, 0}, far = 0;
        dev.begin_rendering(t.target, t.depth, clear, &far);
        dev.set_viewport(0, 0, static_cast<float>(W), static_cast<float>(H), 0, 1);
        dev.set_scissor({0, 0, W, H});
        const bool ok = world.draw(v, list, [&] { return sky.draw(v); }) && things.draw(v, seen);
        dev.end_rendering();
        dev.read_image(t.target, t.back, 0);
        dev.submit_slot(t.at);
        dev.wait_slot(t.at);
        t.at ^= 1;
        return ok;
    };
    View v;
    v.tan_y = 0.6f, v.tan_x = 0.6f * kAspect;
    const auto all = [&](std::uint32_t c, int r, int g, int b, int a) { return is(c, r, g, b) && std::abs(static_cast<int>(c >> 24) - a) <= 2; };
    v.covers = true, v.cut.on = true, v.cut.normal = {0, 1, 0}, v.cut.from = 0;
    check(!picture(v), "a cut without its shaders is refused");
    world.set_cut(kCutFirst), things.set_cut(kCutFirst);
    const auto upper = [&](const View& w, float x, float z) { return t.at_point(w, {x, 0.5f, z}); };
    const auto under = [&](const View& w, float x, float z) { return all(t.at_point(w, {x, -0.5f, z}), 0, 0, 0, 0); };
    for (const bool turned : {false, true}) {
        View w = v;
        if (turned) w.right = {-v.right.x, -v.right.y, -v.right.z};  // as a mirror has it
        std::printf("[world]   %s\n", turned ? "turned over" : "as it is");
        check(picture(w) && tested == 7, "drawn, what is all under the plane not among it");
        check(all(upper(w, 0, 10), 255, 0, 0, 255) && under(w, 0, 10), "a tie's upper half alone, its own colour");
        check(all(upper(w, -8, 10), 0, 0, 255, 255) && under(w, -8, 10), "the terrain's");
        check(all(upper(w, -15, 60), 0, 0, 255, 255) && under(w, -15, 60), "a stand-in's");
        check(all(upper(w, 3.5f, 10), 255, 255, 255, 255) && under(w, 3.5f, 10), "a cutout's");
        check(all(upper(w, -4, 10), 128, 0, 0, 128) && under(w, -4, 10), "what mixes, over nothing: half there");
        check(all(upper(w, 10, 10), 255, 255, 255, 255) && under(w, 10, 10), "an object's");
        check(all(t.at_point(w, {0, 4, 10}), 255, 255, 255, 255) && all(t.at_point(w, {-4, 4, 10}), 128, 128, 128, 128), "one above it, and one that fades");
        check(all(upper(w, 7, 10), 0, 255, 0, 255) && all(t.at_point(w, {4, 4, 10}), 0, 255, 0, 255), "what has one side, seen from it");
        check(all(upper(w, 2, 10), 0, 0, 0, 0), "and not from the other");
        check(all(t.at_point(w, {0, 0.55f, 1}), 255, 255, 255, 255) && all(t.at_point(w, {0, 0.2f, 1}), 0, 0, 0, 0), "the sky where it is");
    }
    View p = v;
    p.cut = {}, p.plain = true;
    check(picture(p) && all(t.at_point(p, {0, 0.5f, 10}), 255, 0, 0, 255) && all(t.at_point(p, {0, -0.5f, 10}), 255, 0, 0, 255), "no cut, the light left out");
    p.plain = false;
    check(picture(p) && !is(t.at_point(p, {0, 0.5f, 10}), 255, 0, 0), "and with the light");
    check(world.stats().not_drawn == 0 && things.stats().not_drawn == 0, "nothing left out");
}

// A green wall on the left, a half red pane in front of it all, and a sky of two shells and stars, with each way of the depth
void sky(gpu::Device& dev) {
    Bench t(dev, W, H);
    Made L;
    Mesh wall, pane;
    wall.part[0] = L.quad(10, 0, Surface::Opaque);
    pane.part[0] = L.quad(1, 0, Surface::Blend);
    L.add_class(WorldKind::Shrub, wall);
    L.add({-12, 0, 20}, kGreen, kGreen);
    L.instances.back().bounds = {{-12, 0, 20}, 15};
    L.add_class(WorldKind::Shrub, pane);
    L.add({4, 0, 10}, 0x40000080u, kWhite);
    WorldRenderer world(dev, 1, 2);
    SkyRenderer r(dev, kSkyFirst, 2);
    std::string error;
    const Texture tex[2] = {{t.tex, {0, 0, 1, 1}}, {t.tex, {0, 0, 1, 1}}};
    if (!world.load(L.level(), {L.vertices, L.terrain, L.indices, L.ranges, L.meshes, {tex, 1}, {}, L.colours}, error)) return check(false, error.c_str());
    // shell 0: blue all over what is ahead. Shell 1: a small square ahead, half white, which its part turns a quarter to the right
    std::vector<SkyVertex> v;
    const auto square = [&](float half, std::uint32_t rgba) {
        for (int i = 0; i < 4; ++i) v.push_back({{(i & 1) ? half : -half, (i & 2) ? half : -half, 1}, rgba, (i & 1) ? 1.0f : 0.0f, (i & 2) ? 1.0f : 0.0f});
    };
    square(50, 0xffff0000u), square(0.1f, 0x80ffffffu);
    const std::uint32_t idx[] = {0, 1, 2, 2, 1, 3, 4, 5, 6, 6, 5, 7};
    const SkyRange ranges[] = {{0, 6, -1}, {6, 6, 0}};
    const SkyMeshes::Shell shells[] = {{0, 1}, {1, 1}};
    if (!r.load({v, idx, ranges, shells, tex}, error)) return check(false, error.c_str());
    const float c = std::cos(0.5f), s = std::sin(0.5f);
    SkyPart parts[3];
    parts[0].shell = 0, parts[2] = {1, {c, 0, -s}, {0, 1, 0}, {s, 0, c}};
    const SkySprite stars[] = {{{0, 25, 50}, 3, 0.3f, 0x80000080u, -1}, {{0, -25, 50}, 3, 0.3f, 0x80008000u, 1}, {{-30, 0, 50}, 3, 0, 0x80000080u, -1}};
    for (const bool reversed : {true, false}) {
        View view;
        view.right = {1, 0, 0}, view.up = {0, -1, 0}, view.forward = {0, 0, 1};
        view.eye = {0, 0, 0.5f};  // (the sky goes with it)
        view.tan_x = kAspect, view.tan_y = 1;
        if (!reversed) view.depth = {false, 1000.0f / 999.9f, -0.1f * 1000.0f / 999.9f};
        DrawList list;
        cull_world(L.level(), view, list);
        dev.wait_slot(0);
        dev.begin_slot(0);
        world.begin_frame(0, {});
        if (!r.begin_frame(0, {parts, stars})) check(false, "begin_frame");
        const float clear[4] = {0, 0, 0, 1}, far = reversed ? 0.0f : 1.0f;
        dev.begin_rendering(t.target, t.depth, clear, &far);
        dev.set_viewport(0, 0, static_cast<float>(W), static_cast<float>(H), 0, 1);
        dev.set_scissor({0, 0, W, H});
        if (!world.draw(view, list, [&] { return r.draw(view); })) check(false, "draw");
        dev.end_rendering();
        dev.read_image(t.target, t.back, 0);
        dev.submit_slot(0);
        dev.wait_slot(0);
        const auto to = [&](float x, float y, float z) { return t.at_point(view, {x, y, z + 0.5f}); };
        check(is(to(0, 0, 1), 0, 0, 255), "the sky where there is nothing");
        check(is(t.at_point(view, {-10, 0, 20}), 0, 255, 0), "the wall hides it, and its stars");
        check(is(to(s, 0, c), 128, 128, 255, 3), "a shell turned by its part, mixed over the one before");
        check(is(to(0, 25, 50), 255, 0, 255) && is(to(0, -25, 50), 0, 255, 255), "the stars add their light");
        check(is(to(0, 25 + 3.4f, 50), 0, 0, 255), "a star's size");
        show("the pane", t.at_point(view, {4, 0, 10}));
        check(is(t.at_point(view, {4, 0, 10}), 128, 0, 127, 3), "what mixes has the sky behind it");
    }
    // a wide sheet that goes away from the eye, black at its near side and white at its far one: the middle of it on the picture is grey
    // when it is flat, and darker in perspective
    v = {{{-1, -1, 1}, 0xff000000u, 0, 0}, {{-1, 1, 1}, 0xff000000u, 0, 1}, {{4, -4, 4}, 0xffffffffu, 1, 0}, {{4, 4, 4}, 0xffffffffu, 1, 1}};
    const std::uint32_t sheet[] = {0, 1, 2, 2, 1, 3};
    const SkyRange one[] = {{0, 6, -1}};
    const SkyMeshes::Shell shell[] = {{0, 1}};
    for (const bool flat : {false, true}) {
        if (!r.load({v, sheet, one, shell, tex, flat}, error)) return check(false, error.c_str());
        View view;
        view.right = {1, 0, 0}, view.up = {0, -1, 0}, view.forward = {0, 0, 1};
        view.tan_x = kAspect, view.tan_y = 1;
        dev.wait_slot(0);
        dev.begin_slot(0);
        if (!r.begin_frame(0, {{parts, 1}, {}})) check(false, "begin_frame");
        const float clear[4] = {0, 0, 0, 1}, far = 0;
        dev.begin_rendering(t.target, t.depth, clear, &far);
        dev.set_viewport(0, 0, static_cast<float>(W), static_cast<float>(H), 0, 1);
        dev.set_scissor({0, 0, W, H});
        if (!r.draw(view)) check(false, "draw");
        dev.end_rendering();
        dev.read_image(t.target, t.back, 0);
        dev.submit_slot(0);
        dev.wait_slot(0);
        const std::uint32_t middle = t.at_point(view, {0, 0, 1});
        show(flat ? "the middle of a flat sheet" : "the middle of one in perspective", middle);
        check(flat ? is(middle, 128, 128, 128, 4) : is(middle, 51, 51, 51, 4), "a sheet that goes away");
    }
    dev.wait_idle();
}

constexpr gpu::ShaderId kEffectFirst = kSkyFirst + kSkyShaders;

// Effects before and behind a green wall, with each way of the depth
void effects(gpu::Device& dev) {
    Bench t(dev, W, H);
    Made L;
    Mesh wall;
    wall.part[0] = L.quad(10, 0, Surface::Opaque);
    L.add_class(WorldKind::Shrub, wall);
    L.add({-12, 0, 20}, kGreen, kGreen);
    L.instances.back().bounds = {{-12, 0, 20}, 15};
    WorldRenderer world(dev, 1, 2);
    EffectRenderer r(dev, kEffectFirst, 2);
    std::string error;
    const Texture tex[1] = {{t.tex, {0, 0, 1, 1}}};
    if (!world.load(L.level(), {L.vertices, L.terrain, L.indices, L.ranges, L.meshes, tex, {}, L.colours}, error)) return check(false, error.c_str());
    const EffectTexture textures[] = {{tex[0], 0}, {{t.tex, {1, 0, 1, 1}}, 0}};  // (the second: another sampler, so another draw)
    r.textures(textures);
    std::vector<EffectQuad> q;
    const auto add = [&](Vec3 at, float half, std::uint32_t rgba, bool adds, EffectQuad::Shape shape = EffectQuad::Shape::Flat, std::int32_t texture = -1) -> EffectQuad& {
        EffectQuad e;
        e.at = at, e.shape = shape, e.adds = adds, e.texture = texture;
        for (int i = 0; i < 4; ++i) e.corner[i] = {(i & 1) ? half : -half, (i & 2) ? half : -half, 0}, e.rgba[i] = rgba;
        q.push_back(e);
        return q.back();
    };
    using Shape = EffectQuad::Shape;
    add({-5, 0, 25}, 1, 0x80808080u, false);                   // behind the wall
    add({-5, 4, 10}, 1, 0x40000080u, false);                   // half red before it
    add({0, 0, 10}, 1, 0x80000080u, true, Shape::Flat, 0);     // red,
    add({0, 0, 10}, 1, 0x80008000u, true, Shape::Facing, 1);   // and green added to it,
    add({0, 0, 10}, 0.5f, 0x40800000u, false);                 // half blue over them in the middle
    add({4, 0, 10}, 1, 0x80808080u, true).fade_near = 8, q.back().fade_in = 4;
    add({4, 4, 10}, 1, 0x80808080u, true).fade_far = 14, q.back().fade_out = 16;
    add({4, -4, 10}, 1, 0x80808080u, true).nearest = 11;
    add({0, 5, 10}, 2, 0x80808080u, true, Shape::Facing).ease = 10;  // half its size
    EffectQuad& line = add({0, -6, 10}, 0, 0x80000080u, false, Shape::Line);
    line.corner[0] = {-3, 0, 0}, line.corner[1] = {3, 0, 0}, line.rgba[1] = 0x80800000u, line.width = 0.05f;
    EffectQuad& ribbon = add({8, -4, 10}, 0, 0x80808080u, false, Shape::Ribbon);
    ribbon.corner[0] = {0, -2, 0}, ribbon.corner[1] = {0, 2, 0}, ribbon.rgba[1] = 0x80008000u, ribbon.width = 1, ribbon.width_end = 0.5f;
    add({-9, -5, 10}, 1, 0x80000080u, false).clear = 0.25f;     // red, three quarters of it fog
    add({-9, 8, 10}, 1, 0x40000080u, true).clear = 0;           // half of the fog's colour added
    for (const bool reversed : {true, false}) {
        View view;
        view.right = {1, 0, 0}, view.up = {0, -1, 0}, view.forward = {0, 0, 1};
        view.tan_x = kAspect, view.tan_y = 1;
        view.fog_colour = {0, 0.2f, 0.8f};
        if (!reversed) view.depth = {false, 1000.0f / 999.9f, -0.1f * 1000.0f / 999.9f};
        DrawList list;
        cull_world(L.level(), view, list);
        dev.wait_slot(0);
        dev.begin_slot(0);
        world.begin_frame(0, {});
        const std::span<const EffectQuad> all{q};
        if (!r.begin_frame(0, reversed ? all.first(3) : all)) check(false, "begin_frame");
        const float clear[4] = {0, 0, 0, 1}, far = reversed ? 0.0f : 1.0f;
        dev.begin_rendering(t.target, t.depth, clear, &far);
        dev.set_viewport(0, 0, static_cast<float>(W), static_cast<float>(H), 0, 1);
        dev.set_scissor({0, 0, W, H});
        if (!world.draw(view, list) || !r.draw(view, 0, 3)) check(false, "first effects");
        std::uint32_t first = 3;
        if (reversed) {
            const std::vector<EffectQuad> overflow(512);
            check(!r.append(overflow, first), "a full slot declines more effects");
            check(r.append(all.subspan(3), first) && first == 3, "the next draw follows the first three effects");
        }
        if (!r.draw(view, first)) check(false, "remaining effects");
        dev.end_rendering();
        dev.read_image(t.target, t.back, 0);
        dev.submit_slot(0);
        dev.wait_slot(0);
        const auto to = [&](float x, float y) { return t.at_point(view, {x, y, 10}); };
        check(is(t.at_point(view, {-5, 0, 25}), 0, 255, 0), "an effect behind the wall is hidden");
        check(is(to(-5, 4), 128, 127, 0, 3), "one before it covers as much as its alpha says");
        check(is(to(0.75f, 0), 255, 255, 0), "two add their light");
        check(is(to(0.2f, 0), 127, 127, 128, 3), "one that covers, over what adds: their order");
        check(is(to(4, 0), 128, 128, 128, 3), "faded for being near");
        check(is(to(4, 4), 64, 64, 64, 3), "faded for being far");
        check(is(to(4, -4), 0, 0, 0), "too near to be drawn");
        check(is(to(0.8f, 5), 255, 255, 255) && is(to(1.2f, 5), 0, 0, 0), "the size of one that faces the view, eased");
        check(is(to(-9, -5), 64, 38, 153, 3), "one in the fog");
        check(is(to(-9, 8), 0, 26, 102, 3), "what adds, all fog");
        check(is(to(-2, -6.3f), 212, 0, 43, 10) && is(to(2, -5.7f), 43, 0, 212, 10), "a line, from one colour to the other");
        check(is(to(0, -6.7f), 0, 0, 0) && is(to(0, -5.3f), 0, 0, 0), "its width");
        check(is(to(8.7f, -5.6f), 230, 255, 230, 14), "a ribbon turned to the eye, white at its start");
        check(is(to(8.7f, -2.3f), 0, 0, 0) && is(to(8.3f, -2.4f), 26, 255, 26, 16), "narrower, and green, at its end");
    }
    dev.wait_idle();
}

// A floor seen at a slant, stripes running away from the eye: blurred as far as its length asks, sharp with anisotropic filtering
void slant(gpu::Device& dev) {
    Bench t(dev, W, H);
    constexpr std::uint32_t kSide = 32, kMips = 6;
    gpu::Image* stripes = dev.make_image(gpu::ImageKind::Texture, kSide, kSide, 1, kMips);
    gpu::Buffer* from = dev.make_buffer(gpu::BufferKind::Staging, 4 * 2 * kSide * kSide);
    dev.begin_slot(0);
    std::uint64_t at = 0;
    for (std::uint32_t m = 0; m < kMips; ++m) {
        const std::uint32_t n = kSide >> m;
        for (std::uint32_t k = 0; k < n * n; ++k) {
            const std::uint32_t px = n == 1 ? 0x80808080u : k % n < n / 2 ? 0x80000000u : 0x80ffffffu;
            std::memcpy(from->ptr + at + 4 * k, &px, 4);
        }
        dev.upload_image(stripes, 0, m, from, at);
        at += 4 * n * n;
    }
    dev.sample(stripes);
    dev.submit_slot(0);
    dev.wait_slot(0);
    EffectRenderer r(dev, kEffectFirst, 2);
    View view;
    view.right = {1, 0, 0}, view.up = {0, -1, 0}, view.forward = {0, 0, 1};
    view.tan_x = kAspect, view.tan_y = 1;
    EffectQuad floor;
    floor.at = {0, 1, 50};
    floor.rgba[0] = floor.rgba[1] = floor.rgba[2] = floor.rgba[3] = 0xff808080u;
    for (int i = 0; i < 4; ++i) floor.corner[i] = {(i & 1) ? 2.0f : -2.0f, 0, (i & 2) ? 49.0f : -49.0f}, floor.uv[i][0] = (i & 1) ? 1.0f : 0.0f, floor.uv[i][1] = (i & 2) ? 200.0f : 0.0f;
    floor.texture = 0;
    int apart[2] = {};
    for (const std::uint8_t sharp : {0, 1}) {
        const EffectTexture tex[] = {{{stripes, {1, 1, 1, 0, sharp}}, 0}};
        r.textures(tex);
        dev.begin_slot(0);
        if (!r.begin_frame(0, {&floor, 1})) check(false, "begin_frame");
        const float clear[4] = {0, 0, 0, 1}, far = 0;
        dev.begin_rendering(t.target, t.depth, clear, &far);
        dev.set_viewport(0, 0, static_cast<float>(W), static_cast<float>(H), 0, 1);
        dev.set_scissor({0, 0, W, H});
        if (!r.draw(view)) check(false, "draw");
        dev.end_rendering();
        dev.read_image(t.target, t.back, 0);
        dev.submit_slot(0);
        dev.wait_slot(0);
        const auto grey = [&](float x) { return static_cast<int>(t.at_point(view, {x, 1, 8}) & 255u); };
        apart[sharp] = grey(1) - grey(-1);
    }
    std::printf("[world]   the stripes at a slant: %d apart, anisotropic %d\n", apart[0], apart[1]);
    check(apart[1] > apart[0] + 60, "anisotropic filtering keeps what a slant would blur");
    dev.wait_idle();
    dev.destroy(stripes), dev.destroy(from);
}

constexpr gpu::ShaderId kSurfaceFirst = kEffectFirst + kEffectShaders;

// Surfaces over one another: what each mix, the fog, the cut, the turning texture and the depth do; added in two goes
void surfaces(gpu::Device& dev) {
    Bench t(dev, W, H);
    gpu::Image* im = dev.make_image(gpu::ImageKind::Texture, 2, 1, 2, 1);  // red and green; blue, the second half of it half there
    gpu::Buffer* from = dev.make_buffer(gpu::BufferKind::Staging, 16);
    const std::uint32_t px[4] = {0xff0000ffu, 0xff00ff00u, 0xffff0000u, 0x40ff0000u};
    std::memcpy(from->ptr, px, sizeof px);
    dev.begin_slot(0);
    dev.upload_image(im, 0, 0, from, 0), dev.upload_image(im, 1, 0, from, 8);
    dev.sample(im);
    dev.submit_slot(0);
    dev.wait_slot(0);
    SurfaceRenderer r(dev, kSurfaceFirst, 2);
    const EffectTexture tex[] = {{{im, {0, 0, 0, 0}}, 0}, {{im, {0, 0, 0, 0}}, 1}};
    r.textures(tex);
    std::vector<SurfaceVertex> v;
    std::vector<SurfaceBatch> b;
    const auto add = [&](float x, float y, float z, std::uint32_t rgba, SurfaceBatch::Mix mix, std::int32_t texture = -1) -> SurfaceBatch& {
        SurfaceBatch s;
        s.first = static_cast<std::uint32_t>(v.size()), s.count = 6, s.mix = mix, s.texture = texture;
        for (const int c : {0, 1, 2, 2, 1, 3}) {
            SurfaceVertex a;
            a.at = {x + ((c & 1) ? 1.0f : -1.0f), y + ((c & 2) ? 1.0f : -1.0f), z}, a.rgba = rgba;
            a.uv[0] = (c & 1) ? 4.0f : 3.0f, a.uv[1] = (c & 2) ? 1.0f : 0.0f;  // (repeated)
            v.push_back(a);
        }
        b.push_back(s);
        return b.back();
    };
    using Mix = SurfaceBatch::Mix;
    add(0, 0, 10, 0x20000080u, Mix::Solid).writes_depth = true;  // red, whatever its alpha
    add(0, 0, 11, 0x80808080u, Mix::Covers);                     // hidden by it
    add(0, 0, 9, 0x40800000u, Mix::Covers);                      // half blue over it
    add(4, 0, 10, 0x80808080u, Mix::Covers, 0);                  // the texture
    SurfaceBatch& turning = add(-4, 0, 10, 0x80808080u, Mix::Solid, 0);
    turning.next = 1, turning.turned = 0.25f;
    add(0, 4, 10, 0x80808080u, Mix::Adds).opacity = 0.5f;
    add(4, 4, 10, 0x80808080u, Mix::Covers, 1).cut = 0.75f;
    SurfaceBatch& hides = add(8, 4, 9.9f, 0x80808080u, Mix::Covers, 1);  // the half there hides what is behind, the rest does not
    hides.writes_depth = true, hides.depth_cut = 0.75f;
    add(8, 4, 10, 0x80000080u, Mix::Adds);
    add(-8, 0, 10, 0x80808080u, Mix::Solid);
    add(-8, 0, 10, 0x40800000u, Mix::Takes);
    // pictures over a colour, all of one texture: as much as its right half's alpha (a quarter), the blue of its left half
    const auto layers = [&](SurfaceBatch& s, std::uint32_t pairs, bool takes) {
        for (std::uint32_t k = s.first; k < s.first + 6; ++k) v[k].layers = 0x80808080u;
        s.layers.pairs = pairs, s.layers.takes = takes;
        for (int k = 0; k < 4; ++k) s.layers.scale[k] = 0, s.layers.at[k][0] = (k & 1) != 0 ? 0.25f : 0.75f;
    };
    layers(add(-8, -4, 10, 0x80000040u, Mix::Solid, 1), 1, false);
    layers(add(-4, -4, 10, 0x80000040u, Mix::Solid, 1), 1, true);
    layers(add(0, -4, 10, 0x80000040u, Mix::Solid, 1), 2, false);
    add(4, -4, 10, 0x80808080u, Mix::Solid);
    layers(add(4, -4, 10, 0x40000040u, Mix::Covers, 1), 1, false);
    const std::size_t first_vertices = v.size(), first_batches = b.size();
    SurfaceBatch& fogged = add(-4, 4, 10, 0x80000080u, Mix::Solid);
    fogged.fog_colour = {0, 1, 0}, fogged.clear_most = 0.75f;
    add(8, 0, 10, 0x10808080u, Mix::Solid, 1).texture_alpha = false;
    for (const bool reversed : {true, false})
        for (int slot = 0; slot < 2; ++slot) {
            View view;
            view.right = {1, 0, 0}, view.up = {0, -1, 0}, view.forward = {0, 0, 1};
            view.tan_x = kAspect, view.tan_y = 1;
            if (!reversed) view.depth = {false, 1000.0f / 999.9f, -0.1f * 1000.0f / 999.9f};
            dev.wait_slot(slot);
            dev.begin_slot(slot);
            r.begin_frame(slot);
            const float clear[4] = {0, 0, 0, 1}, far = reversed ? 0.0f : 1.0f;
            dev.begin_rendering(t.target, t.depth, clear, &far);
            dev.set_viewport(0, 0, static_cast<float>(W), static_cast<float>(H), 0, 1);
            dev.set_scissor({0, 0, W, H});
            check(r.add({v.data(), first_vertices}, {b.data(), first_batches}) == 0 && r.draw(view), "the first go");
            std::vector<SurfaceBatch> rest(b.begin() + static_cast<std::ptrdiff_t>(first_batches), b.end());
            for (SurfaceBatch& s : rest) s.first -= static_cast<std::uint32_t>(first_vertices);
            const std::uint32_t at = r.add(std::span(v).subspan(first_vertices), rest);
            check(at == first_batches && r.draw(view, at), "the second");
            std::vector<SurfaceVertex> many(9000, v[0]);  // (more than the buffer has left: another, and what is drawn stays)
            SurfaceBatch none;
            check(r.add(many, {&none, 1}) == b.size() && r.draw(view, static_cast<std::uint32_t>(b.size())), "many more");
            dev.end_rendering();
            dev.read_image(t.target, t.back, 0);
            dev.submit_slot(slot);
            dev.wait_slot(slot);
            const auto to = [&](float x, float y) { return t.at_point(view, {x, y, 10}); };
            check(is(to(0, 0), 128, 0, 127, 3), "a solid one hides what is farther, one that covers goes over it");
            check(is(to(3.5f, 0), 255, 0, 0) && is(to(4.5f, 0), 0, 255, 0), "its texture, repeated");
            check(is(to(-4.5f, 0), 191, 0, 64, 3) && is(to(-3.5f, 0), 0, 191, 64, 3), "a texture on its way to another");
            check(is(to(0, 4), 128, 128, 128, 3), "light added by a given share");
            check(is(to(3.5f, 4), 0, 0, 255) && is(to(4.5f, 4), 0, 0, 0), "cut where there is little of it");
            check(is(to(7.7f, 4), 0, 0, 255) && is(to(8.6f, 4), 255, 0, 64, 4), "the depth only where there is enough of it");
            check(is(to(-8, 0), 255, 255, 127, 3), "light taken from what is behind");
            check(is(to(-4, 4), 191, 64, 0, 3), "the fog's most left");
            check(is(to(-8, -4), 128, 0, 64, 3) && is(to(0, -4), 128, 0, 128, 3), "pictures' light over a colour, once and twice");
            check(is(to(-4, -4), 159, 0, 0, 3), "taken from it");
            check(is(to(4, -4), 191, 127, 191, 3), "over one that lets through what is behind");
            check(is(to(8.5f, 0), 0, 0, 255), "the texture's alpha left out");
        }
    dev.wait_idle();
    dev.destroy(im), dev.destroy(from);
}

constexpr gpu::ShaderId kUiFirst = kSurfaceFirst + kSurfaceShaders;

// The interface over a picture, in a wide view, a narrow one and a part of the target: its places, mixes, clips and cells
void ui(gpu::Device& dev) {
    Bench t(dev, W, H);
    gpu::Image* im = dev.make_image(gpu::ImageKind::Texture, 4, 1, 1, 1);  // red, green, blue; the last a quarter there
    gpu::Buffer* from = dev.make_buffer(gpu::BufferKind::Staging, 16);
    const std::uint32_t px[4] = {0xff0000ffu, 0xff00ff00u, 0xffff0000u, 0x40ffffffu};
    std::memcpy(from->ptr, px, sizeof px);
    dev.begin_slot(0);
    dev.upload_image(im, 0, 0, from, 0);
    dev.sample(im);
    dev.submit_slot(0);
    dev.wait_slot(0);
    UiRenderer r(dev, kUiFirst, 2);
    const EffectTexture tex[] = {{{im, {0, 0, 1, 1}}, 0}, {{im, {1, 0, 1, 1}}, 0}};
    r.textures(tex);
    std::vector<UiVertex> v;
    std::vector<UiBatch> b;
    using Mix = UiBatch::Mix;
    using Side = UiBatch::Side;
    // a box of 8 by 8 about (x, y), the texture's texels from u0 to u1 across it
    const auto add = [&](float x, float y, std::uint32_t rgba, Mix mix = Mix::Covers, Side side = Side::Middle, std::int32_t texture = -1, float u0 = 0, float u1 = 4) -> UiBatch& {
        UiBatch s;
        s.first = static_cast<std::uint32_t>(v.size()), s.count = 6, s.mix = mix, s.side = side, s.texture = texture;
        for (const int c : {0, 1, 2, 2, 1, 3}) {
            UiVertex a;
            a.at[0] = x + ((c & 1) ? 4.0f : -4.0f), a.at[1] = y + ((c & 2) ? 4.0f : -4.0f), a.rgba = rgba;
            a.uv[0] = ((c & 1) ? u1 : u0) / 4, a.uv[1] = (c & 2) ? 1.0f : 0.0f;
            v.push_back(a);
        }
        b.push_back(s);
        return b.back();
    };
    add(8, 8, 0x80000080u, Mix::Covers, Side::Left);      // red
    add(56, 8, 0x80008000u, Mix::Covers, Side::Right);    // green
    add(32, 8, 0x80800000u);                              // blue
    add(32, 8, 0x40000080u);                              // half red over it
    add(8, 24, 0x80808080u, Mix::Covers, Side::Middle, 0);
    add(24, 24, 0x80808080u, Mix::Solid);
    add(24, 24, 0x40800000u, Mix::Takes);
    add(40, 24, 0x40808080u, Mix::Adds);
    UiBatch& clipped = add(56, 24, 0x80808080u, Mix::Covers, Side::Right);
    clipped.clip[0] = 56, clipped.clip[3] = 24;
    UiBatch& cut = add(8, 40, 0x80808080u, Mix::Covers, Side::Middle, 0, 2, 4);
    cut.cut = 0.5f;
    add(24, 40, 0x80808080u, Mix::Covers, Side::Middle, 1, 0, 1);  // a cell of one texel, linear: none of its neighbour
    for (std::size_t i = v.size() - 6; i < v.size(); ++i) v[i].cell[0] = v[i].cell[2] = 0.125f, v[i].cell[1] = v[i].cell[3] = 0.5f;
    UiBatch& plain = add(40, 40, 0x80008000u, Mix::Covers, Side::Middle, 0, 3, 4);  // the vertices' colour, the texture's alpha
    plain.texture_colour = false;
    UiBatch& own = add(56, 40, 0x80000000u, Mix::Covers, Side::Middle, 0, 0, 1);  // the texture's colour as it is
    own.vertex_colour = false;
    add(8, 32, 0x80808080u, Mix::Covers, Side::Middle, 0);  // its right side three times nearer than its left
    for (std::size_t i = v.size() - 6; i < v.size(); ++i) v[i].over = v[i].at[0] > 8 ? 3.0f : 1.0f;
    const auto deep = [&](float x, std::uint32_t rgba, float depth, bool tests, bool writes, bool nearer = false) {
        UiBatch& s = add(x, 8, rgba, Mix::Solid);
        s.tests_depth = tests, s.writes_depth = writes, s.nearer_alone = nearer;
        for (std::size_t i = v.size() - 6; i < v.size(); ++i) v[i].depth = depth;
    };
    deep(24, 0x80808080u, 0.5f, false, true);        // white, which hides
    deep(24, 0x80000080u, 0.4f, true, true);         // red behind it
    deep(24, 0x80008000u, 0.5f, true, true);         // green as near
    deep(24, 0x80800000u, 0.5f, true, true, true);   // blue, for which that is not enough
    deep(48, 0x80000080u, 0.5f, true, true);         // red
    deep(48, 0x80008000u, 0.75f, true, false);       // green before it, hiding nothing
    deep(48, 0x80800000u, 0.625f, true, false, true);  // blue between the two
    // (a thing whose left half alone hides what comes after; and one as much there as it is told)
    UiBatch& half = add(16, 40, 0x80808080u, Mix::Covers, Side::Middle, 0, 2, 4);  // (blue, then a quarter of white)
    half.writes_depth = true, half.depth_cut = 0.5f;
    for (std::size_t i = v.size() - 6; i < v.size(); ++i) v[i].depth = 0.5f;
    UiBatch& under = add(16, 40, 0x80800080u, Mix::Solid);
    under.tests_depth = true;
    for (std::size_t i = v.size() - 6; i < v.size(); ++i) v[i].depth = 0.25f;
    UiBatch& told = add(48, 40, 0x00808080u, Mix::Covers);
    told.opacity = 0.25f;
    const std::size_t of_sheet = b.size();
    UiBatch& fill = add(32, 46, 0x80800080u, Mix::Covers, Side::Fill);
    for (std::size_t i = v.size() - 6; i < v.size(); ++i) v[i].at[0] = v[i].at[0] < 32 ? 0.0f : 64.0f, v[i].at[1] = v[i].at[1] < 46 ? 46.0f : 48.0f;
    (void)fill;
    std::vector<UiVertex> other_way = v;
    for (UiVertex& a : other_way) a.depth = 1 - a.depth;
    const gpu::Rect areas[] = {{0, 0, W, H}, {W / 2 - H / 4, 0, H / 2, H}, {W / 2, H / 2, W / 2, H / 2}};  // wide, narrow, a corner
    for (const gpu::Rect& area : areas)
        for (int slot = 0; slot < 2; ++slot) {
            UiDrawList list;
            list.width = 64, list.height = 48, list.spread = slot == 0 ? 1.0f : 0.5f, list.rows_up = area.x != 0 && slot == 1;
            list.reversed_depth = slot == 0, list.vertices = slot == 0 ? v : other_way, list.batches = b;
            dev.wait_slot(slot);
            dev.begin_slot(slot);
            r.begin_frame(slot);
            const float clear[4] = {0, 0, 0, 1}, far = slot == 0 ? 0.0f : 1.0f;
            dev.begin_rendering(t.target, t.depth, clear, &far);
            check(r.draw(area, list), "the interface drawn");
            list.batches = {b.data() + of_sheet, 1};
            check(r.draw(area, list), "a second list");
            dev.end_rendering();
            dev.read_image(t.target, t.back, 0);
            dev.submit_slot(slot);
            dev.wait_slot(slot);
            const std::uint32_t* back = reinterpret_cast<const std::uint32_t*>(t.back->ptr);
            const float w = static_cast<float>(area.w), h = static_cast<float>(area.h);
            const auto at = [&](float x, float y, Side side = Side::Middle) {
                const UiPlace p = ui_place(list, side, w, h);
                const int ix = area.x + static_cast<int>(x * p.x[0] + p.x[1]), iy = area.y + static_cast<int>(y * p.y[0] + p.y[1]);
                return ix < 0 || iy < 0 || ix >= static_cast<int>(W) || iy >= static_cast<int>(H) ? 0u : back[static_cast<std::size_t>(iy) * W + static_cast<std::size_t>(ix)];
            };
            check(is(at(8, 8, Side::Left), 255, 0, 0) && is(at(56, 8, Side::Right), 0, 255, 0), "what belongs to a side");
            check(is(at(32, 8), 128, 0, 127, 3), "the middle, one over the other");
            check(is(at(24, 8), 0, 255, 0) && is(at(48, 8), 0, 0, 255), "among the depths of the picture");
            check(is(at(5, 24), 255, 0, 0) && is(at(7, 24), 0, 255, 0) && is(at(9, 24), 0, 0, 255) && is(at(11, 24), 64, 64, 64, 3), "a texture");
            check(is(at(5.4f, 32), 0, 255, 0) && is(at(7, 32), 0, 0, 255) && is(at(9, 32), 64, 64, 64, 3), "a texture in perspective");
            check(is(at(24, 24), 255, 255, 127, 3) && is(at(40, 24), 128, 128, 128, 3), "light taken, light added");
            check(is(at(54, 22, Side::Right), 0, 0, 0) && is(at(58, 22, Side::Right), 255, 255, 255) && is(at(58, 26, Side::Right), 0, 0, 0), "a clip that goes with its batch");
            check(is(at(6, 40), 0, 0, 255) && is(at(10, 40), 0, 0, 0), "cut where there is little of it");
            check(is(at(27.5f, 40), 255, 0, 0), "a cell keeps its neighbour out");
            check(is(at(40, 40), 0, 64, 0, 3) && is(at(56, 40), 255, 0, 0), "one's colour, the other's alpha");
            check(is(at(14, 40), 0, 0, 255) && is(at(18, 40), 255, 0, 255), "the depth of a part of it alone");
            check(is(at(48, 40), 64, 64, 64, 3), "as much of it as it is told");
            check(is(at(0.5f, 47, Side::Fill), 255, 0, 255) && is(at(63.5f, 47, Side::Fill), 255, 0, 255), "from side to side");
            const UiPlace m = ui_place(list, Side::Middle, w, h), l = ui_place(list, Side::Left, w, h);
            check(std::abs(m.x[0] - std::abs(m.y[0])) < 1.0e-4f * m.x[0], "the sheet keeps its shape");
            check(w < h ? l.x[1] == m.x[1] && m.y[1] > 0 : slot == 0 ? std::abs(l.x[1]) <= 0.5f : std::abs(l.x[1] - m.x[1] / 2) <= 0.5f, "as far to the side as asked");
            if (area.x != 0) check(is(back[static_cast<std::size_t>(area.y) * W + static_cast<std::size_t>(area.x) - 1], 0, 0, 0), "nothing outside its area");
        }
    dev.wait_idle();
    dev.destroy(im), dev.destroy(from);
}

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    const std::string dir = argv[1];
    gpu_test::Headless vk;
    std::string error;
    if (!vk.init(std::atoi(argv[2]), error)) return std::printf("[world] no device: %s\n", error.c_str()), 2;
    std::printf("[world] on %s\n", vk.name.c_str());
    const std::vector<char> vs = file(dir + "/world.vert.spv"), fs = file(dir + "/world.frag.spv"), cs = file(dir + "/world_cutout.frag.spv"),
                            gs = file(dir + "/world_fringe.frag.spv"), ts = file(dir + "/terrain.vert.spv"), is = file(dir + "/stand_in.vert.spv"),
                            os = file(dir + "/object.vert.spv"), sv = file(dir + "/shadow.vert.spv"), sc = file(dir + "/shadow_cover.vert.spv"),
                            sf = file(dir + "/shadow.frag.spv"), kv = file(dir + "/sky.vert.spv"), kf = file(dir + "/sky.frag.spv"),
                            pv = file(dir + "/sky_sprite.vert.spv"), pf = file(dir + "/sky_sprite.frag.spv"), ev = file(dir + "/effect.vert.spv"),
                            ef = file(dir + "/effect.frag.spv"), uv = file(dir + "/surface.vert.spv"), uf = file(dir + "/surface.frag.spv"),
                            mv = file(dir + "/surface_layers.vert.spv"), mf = file(dir + "/surface_layers.frag.spv"),
                            iv = file(dir + "/ui.vert.spv"), ip = file(dir + "/ui.frag.spv"), lv = file(dir + "/lit_world.vert.spv"),
                            lt = file(dir + "/lit_terrain.vert.spv"), ls = file(dir + "/lit_stand_in.vert.spv"), lf = file(dir + "/lit_world.frag.spv"),
                            lc = file(dir + "/lit_cutout.frag.spv"), lg = file(dir + "/lit_fringe.frag.spv"), lo = file(dir + "/lit_object.vert.spv"),
                            ct = file(dir + "/cast_terrain.vert.spv"), cf = file(dir + "/cast.frag.spv"), cc = file(dir + "/cast_cutout.frag.spv"),
                            of = file(dir + "/lit_object.frag.spv"), oc = file(dir + "/lit_object_cutout.frag.spv"), og = file(dir + "/lit_object_fringe.frag.spv");
    const std::vector<char> dw = file(dir + "/cut_world.vert.spv"), dt = file(dir + "/cut_terrain.vert.spv"), di = file(dir + "/cut_stand_in.vert.spv"), dobj = file(dir + "/cut_object.vert.spv");
    const std::vector<char> mir = file(dir + "/shine_world.vert.spv"), mif = file(dir + "/shine.frag.spv");
    const auto world_near_vert = file(dir + "/world_near.vert.spv");
    const auto world_near_terrain_vert = file(dir + "/world_near_terrain.vert.spv");
    const auto world_near_stand_in_vert = file(dir + "/world_near_stand_in.vert.spv");
    const auto world_near_cut_vert = file(dir + "/world_near_cut.vert.spv");
    const auto world_near_cut_terrain_vert = file(dir + "/world_near_cut_terrain.vert.spv");
    const auto world_near_cut_stand_in_vert = file(dir + "/world_near_cut_stand_in.vert.spv");
    const auto world_near_lit_vert = file(dir + "/world_near_lit.vert.spv");
    const auto world_near_lit_terrain_vert = file(dir + "/world_near_lit_terrain.vert.spv");
    const auto world_near_lit_stand_in_vert = file(dir + "/world_near_lit_stand_in.vert.spv");
    const auto world_near_shine_vert = file(dir + "/world_near_shine.vert.spv");
    const auto world_object_frag = file(dir + "/world_object.frag.spv");
    const auto world_object_cutout_frag = file(dir + "/world_object_cutout.frag.spv");
    const auto world_object_fringe_frag = file(dir + "/world_object_fringe.frag.spv");
    const gpu::ShaderBlob blobs[] = {{kShineFirst + kShineVert, gpu::ShaderStage::Vertex, mir.data(), mir.size()},
                                     {1 + kNearWorldVert, gpu::ShaderStage::Vertex, world_near_vert.data(), world_near_vert.size()},
                                     {1 + kNearTerrainVert, gpu::ShaderStage::Vertex, world_near_terrain_vert.data(), world_near_terrain_vert.size()},
                                     {1 + kNearStandInVert, gpu::ShaderStage::Vertex, world_near_stand_in_vert.data(), world_near_stand_in_vert.size()},
                                     {kCutFirst + kNearCutWorldVert, gpu::ShaderStage::Vertex, world_near_cut_vert.data(), world_near_cut_vert.size()},
                                     {kCutFirst + kNearCutTerrainVert, gpu::ShaderStage::Vertex, world_near_cut_terrain_vert.data(), world_near_cut_terrain_vert.size()},
                                     {kCutFirst + kNearCutStandInVert, gpu::ShaderStage::Vertex, world_near_cut_stand_in_vert.data(), world_near_cut_stand_in_vert.size()},
                                     {kLitFirst + kNearLitWorldVert, gpu::ShaderStage::Vertex, world_near_lit_vert.data(), world_near_lit_vert.size()},
                                     {kLitFirst + kNearLitTerrainVert, gpu::ShaderStage::Vertex, world_near_lit_terrain_vert.data(), world_near_lit_terrain_vert.size()},
                                     {kLitFirst + kNearLitStandInVert, gpu::ShaderStage::Vertex, world_near_lit_stand_in_vert.data(), world_near_lit_stand_in_vert.size()},
                                     {kShineFirst + kNearShineVert, gpu::ShaderStage::Vertex, world_near_shine_vert.data(), world_near_shine_vert.size()},
                                     {1 + kWorldFrag, gpu::ShaderStage::Fragment, world_object_frag.data(), world_object_frag.size()},
                                     {1 + kWorldCutoutFrag, gpu::ShaderStage::Fragment, world_object_cutout_frag.data(), world_object_cutout_frag.size()},
                                     {1 + kWorldFringeFrag, gpu::ShaderStage::Fragment, world_object_fringe_frag.data(), world_object_fringe_frag.size()},
                                     {kShineFirst + kShineFrag, gpu::ShaderStage::Fragment, mif.data(), mif.size()},
                                     {kCutFirst + kCutWorldVert, gpu::ShaderStage::Vertex, dw.data(), dw.size()},
                                     {kCutFirst + kCutTerrainVert, gpu::ShaderStage::Vertex, dt.data(), dt.size()},
                                     {kCutFirst + kCutStandInVert, gpu::ShaderStage::Vertex, di.data(), di.size()},
                                     {kCutFirst + kCutObjectVert, gpu::ShaderStage::Vertex, dobj.data(), dobj.size()},
                                     {kCastFirst + kCastTerrainVert, gpu::ShaderStage::Vertex, ct.data(), ct.size()},
                                     {kCastFirst + kCastFrag, gpu::ShaderStage::Fragment, cf.data(), cf.size()},
                                     {kCastFirst + kCastCutoutFrag, gpu::ShaderStage::Fragment, cc.data(), cc.size()},
                                     {kLitFirst + kLitWorldVert, gpu::ShaderStage::Vertex, lv.data(), lv.size()},
                                     {kLitFirst + kLitTerrainVert, gpu::ShaderStage::Vertex, lt.data(), lt.size()},
                                     {kLitFirst + kLitStandInVert, gpu::ShaderStage::Vertex, ls.data(), ls.size()},
                                     {kLitFirst + kLitWorldFrag, gpu::ShaderStage::Fragment, lf.data(), lf.size()},
                                     {kLitFirst + kLitWorldCutoutFrag, gpu::ShaderStage::Fragment, lc.data(), lc.size()},
                                     {kLitFirst + kLitWorldFringeFrag, gpu::ShaderStage::Fragment, lg.data(), lg.size()},
                                     {kLitFirst + kLitObjectVert, gpu::ShaderStage::Vertex, lo.data(), lo.size()},
                                     {kLitFirst + kLitObjectFrag, gpu::ShaderStage::Fragment, of.data(), of.size()},
                                     {kLitFirst + kLitObjectCutoutFrag, gpu::ShaderStage::Fragment, oc.data(), oc.size()},
                                     {kLitFirst + kLitObjectFringeFrag, gpu::ShaderStage::Fragment, og.data(), og.size()},
                                     {1 + kWorldVert, gpu::ShaderStage::Vertex, vs.data(), vs.size()},
                                     {1 + kAffineFrag, gpu::ShaderStage::Fragment, fs.data(), fs.size()},
                                     {1 + kAffineCutoutFrag, gpu::ShaderStage::Fragment, cs.data(), cs.size()},
                                     {1 + kTerrainVert, gpu::ShaderStage::Vertex, ts.data(), ts.size()},
                                     {1 + kAffineFringeFrag, gpu::ShaderStage::Fragment, gs.data(), gs.size()},
                                     {1 + kStandInVert, gpu::ShaderStage::Vertex, is.data(), is.size()},
                                     {kObjectVert, gpu::ShaderStage::Vertex, os.data(), os.size()},
                                     {kShadowFirst + kShadowVert, gpu::ShaderStage::Vertex, sv.data(), sv.size()},
                                     {kShadowFirst + kShadowCoverVert, gpu::ShaderStage::Vertex, sc.data(), sc.size()},
                                     {kShadowFirst + kShadowFrag, gpu::ShaderStage::Fragment, sf.data(), sf.size()},
                                     {kSkyFirst + kSkyVert, gpu::ShaderStage::Vertex, kv.data(), kv.size()},
                                     {kSkyFirst + kSkySpriteVert, gpu::ShaderStage::Vertex, pv.data(), pv.size()},
                                     {kSkyFirst + kSkyFrag, gpu::ShaderStage::Fragment, kf.data(), kf.size()},
                                     {kSkyFirst + kSkySpriteFrag, gpu::ShaderStage::Fragment, pf.data(), pf.size()},
                                     {kEffectFirst + kEffectVert, gpu::ShaderStage::Vertex, ev.data(), ev.size()},
                                     {kEffectFirst + kEffectFrag, gpu::ShaderStage::Fragment, ef.data(), ef.size()},
                                     {kSurfaceFirst + kSurfaceVert, gpu::ShaderStage::Vertex, uv.data(), uv.size()},
                                     {kSurfaceFirst + kSurfaceFrag, gpu::ShaderStage::Fragment, uf.data(), uf.size()},
                                     {kSurfaceFirst + kSurfaceLayersVert, gpu::ShaderStage::Vertex, mv.data(), mv.size()},
                                     {kSurfaceFirst + kSurfaceLayersFrag, gpu::ShaderStage::Fragment, mf.data(), mf.size()},
                                     {kUiFirst + kUiVert, gpu::ShaderStage::Vertex, iv.data(), iv.size()},
                                     {kUiFirst + kUiFrag, gpu::ShaderStage::Fragment, ip.data(), ip.size()}};
    gpu::ShaderTable table;
    table.blobs = blobs, table.count = std::size(blobs);
    auto dev = gpu_test::make_device(vk);
    if (!dev || !dev->init(table, 2, error)) return std::printf("[world] the device: %s\n", error.c_str()), 1;
    near_floor(*dev);
    own_cutout(*dev);
    fixed_picture(*dev);
    plainer(*dev);
    adding(*dev);
    mirroring(*dev);
    pixels(*dev), pixels(*dev, true);
    objects(*dev);
    mirrored(*dev);
    casting(*dev);
    shadows(*dev);
    sky(*dev);
    effects(*dev);
    slant(*dev);
    surfaces(*dev);
    ui(*dev);
    if (argc > 3) bench(*dev);
    std::printf("[world] %s\n", g_bad == 0 ? "passed" : "FAILED");
    return g_bad != 0;
}
