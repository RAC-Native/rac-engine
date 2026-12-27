// tests/gs/scene_marker.cpp: a scene of the game's own renderer inside the GS core's picture (gs_hooks.h's kScene): the MRP's
// triangles before and after it, each hiding it or hidden by it, on a headless Vulkan device. scene_marker <dir of the .spv> <GPU index>;
// run_scene_marker.sh builds and runs it, at the GS's size and at twice that.
#include <rac/gs_gpu/gs_core.h>
#include <rac/gs_gpu/gs_facade_device.h>
#include <rac/gs_gpu/gs_hooks.h>
#include <rac/scene/world_cull.h>
#include <rac/scene/world_renderer.h>

#include "../gpu_vk/headless.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace gs = rac::gs;
namespace core = rac::gs_gpu;
namespace gpu = rac::gpu;
using namespace rac::scene;

namespace {
int g_bad = 0;
void check(bool ok, const char* what) {
    std::printf("[scene_marker] %s: %s\n", what, ok ? "ok" : "FAILED");
    g_bad += !ok;
}
std::vector<char> file(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
constexpr gpu::ShaderId kWorldFirst = 40;
constexpr int kW = 512, kH = 448, kCut = 280;  // (the marker's scissor: the rows above kCut)

// One red square, 3 to each side of the eye's axis at depth 10
struct Level {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices{0, 1, 3, 0, 3, 2}, colours{0x80000080u, 0x80000080u};
    std::vector<Range> ranges;
    std::vector<Mesh> meshes;
    std::vector<WorldClass> classes;
    std::vector<WorldInstance> instances;
    std::vector<Placement> places;
    std::vector<Box> boxes;
    Level() {
        for (int i = 0; i < 4; ++i) {
            Vertex v;
            v.pos = {(i & 1) ? 3.0f : -3.0f, (i & 2) ? 3.0f : -3.0f, 0};
            v.colours = vertex_colours(0, 1, 1);
            vertices.push_back(v);
        }
        ranges.push_back({0, 6, 0, 0, Surface::Opaque, true});
        Mesh m;
        for (auto& part : m.part) part = {0, 1};
        meshes.push_back(m);
        WorldClass c;
        c.kind = WorldKind::Tie;
        c.instance_count = 1;
        c.lod[0] = 20, c.lod[1] = 40, c.lod[2] = 80;
        for (int i = 0; i < 8; ++i) c.box.corner[i] = {(i & 1) ? 3.0f : -3.0f, (i & 2) ? 3.0f : -3.0f, (i & 4) ? 0.1f : -0.1f};
        classes.push_back(c);
        Placement p;
        p.pos = {0, 0, 10};
        places.push_back(p);
        WorldInstance in;
        in.bounds = {{0, 0, 10}, 4.5f};
        in.distance = 200;
        instances.push_back(in);
    }
    WorldLevel level() const { return {classes, instances, places, boxes, 1}; }
};

constexpr double kFarZ = 1000, kPerQ = 8388608;  // the scene's projection's Z: not the one the core begins with

struct Game final : core::Hooks {
    const Level& level;
    WorldRenderer* world = nullptr;
    gpu::Image* white = nullptr;
    std::vector<std::uint32_t> prepared, drawn;
    core::SceneTarget last;
    bool good = true;
    explicit Game(const Level& l) : level(l) {}
    void scene_prepare(std::uint32_t id, const core::SceneTarget& t) override {
        prepared.push_back(id);
        last = t;
        world->begin_frame(t.slot, {});
    }
    bool scene_z(std::uint32_t, double& at_far, double& per_q) override { return at_far = kFarZ, per_q = kPerQ, true; }
    void scene_draw(std::uint32_t id, const core::SceneTarget& t) override {
        drawn.push_back(id);
        View v;
        v.tan_x = v.tan_y = 1;
        v.near_z = t.near_z;
        static DrawList list;
        cull_world(level.level(), v, list);
        good = good && world->draw(v, list) && world->stats().draws != 0;
    }
};

gs::DrawState state(int rows) {
    gs::DrawState s;
    s.prim = 3 | 1 << 3;
    s.frame = std::uint64_t{kW / 64} << 16;
    s.zbuf = 0x1c0;
    s.scissor = std::uint64_t{kW - 1} << 16 | static_cast<std::uint64_t>(rows - 1) << 48;
    s.test = 1u << 16 | 2u << 17;  // (the depth test: nearer or as near)
    s.xyoffset = std::uint64_t{(2048 - kW / 2) * 16} | std::uint64_t{(2048 - kH / 2) * 16} << 32;
    return s;
}
// What a VU1 program would kick, or (`vu` false) the EE: a band of the picture, x0 to x1, at depth w
gs::Primitive band(float x0, float x1, float w, std::uint8_t r, std::uint8_t g, std::uint8_t b, bool vu = true) {
    gs::Primitive p;
    p.type = 3, p.vu = vu, p.st = state(kH);
    for (int i : {0, 1, 3, 0, 3, 2}) {
        gs::Vertex v;
        v.x = (i & 1) ? x1 : x0, v.y = (i & 2) ? 350.0f : 100.0f;
        v.q = 1.0f / w;
        v.z = static_cast<std::uint32_t>(kPerQ / w + kFarZ);
        v.r = r, v.g = g, v.b = b, v.a = 0x80;
        p.v.push_back(v);
    }
    return p;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    const std::string dir = argv[1], out = argv[3];
    setenv("RAC2_RENDERER", "mrp", 1), setenv("RAC2_DUMP_PICTURE", out.c_str(), 1), setenv("RAC2_DUMP_EVERY", "1", 1);
    gpu_test::Headless vk;
    std::string error;
    if (!vk.init(std::atoi(argv[2]), error)) return std::printf("[scene_marker] no device: %s\n", error.c_str()), 2;
    std::printf("[scene_marker] on %s\n", vk.name.c_str());

    namespace F = core::facade;
    const struct {
        gpu::ShaderId id;
        const char* name;
    } shaders[] = {{F::kVert, "gs.vert"},       {F::kFrag, "gs.frag"},     {F::kEarly, "gs_early.frag"}, {F::kFetch, "gs_fetch.frag"}, {F::kDst, "gs_dst.frag"},
                   {F::kMrpGs, "mrp_gs.vert"},  {F::kMrpGsz, "mrp_gsz.vert"},
                   {kWorldFirst + kWorldVert, "world.vert"},   {kWorldFirst + kAffineFrag, "world.frag"}, {kWorldFirst + kAffineCutoutFrag, "world_cutout.frag"},
                   {kWorldFirst + kAffineFringeFrag, "world_fringe.frag"}, {kWorldFirst + kTerrainVert, "terrain.vert"}, {kWorldFirst + kStandInVert, "stand_in.vert"}};
    std::vector<std::vector<char>> spv;
    std::vector<gpu::ShaderBlob> blobs;
    spv.reserve(std::size(shaders));
    for (const auto& s : shaders) {
        spv.push_back(file(dir + "/" + s.name + ".spv"));
        const std::string n = s.name;
        blobs.push_back({s.id, n.ends_with(".vert") ? gpu::ShaderStage::Vertex : gpu::ShaderStage::Fragment, spv.back().data(), spv.back().size()});
    }
    auto owned = gpu_test::make_device(vk);
    gpu::Device& dev = *owned;
    const Level level;
    Game game(level);
    core::set_hooks(&game);
    {
        auto gsr = core::create_gs_core(F::make_device(dev, blobs), error);
        if (!gsr) return std::printf("[scene_marker] the core: %s\n", error.c_str()), 1;

        gpu::Image* white = dev.make_image(gpu::ImageKind::Texture, 1, 1, 1, 1);
        {
            WorldRenderer world(dev, kWorldFirst, core::kGsSlots);
            game.world = &world;
            const Texture tex[1] = {{white, {}}};
            const WorldMeshes m{level.vertices, {}, level.indices, level.ranges, level.meshes, tex, {}, level.colours};
            check(world.load(level.level(), m, error), "the level on the GPU");

            gs::Gs replica;
            gs::Pcrtc crtc;
            crtc.pmode = 1;
            crtc.dispfb1 = std::uint64_t{kW / 64} << 9;
            crtc.display1 = std::uint64_t{kW - 1} << 32 | std::uint64_t{kH - 1} << 44;
            const float clear[4] = {1, 1, 1, 1};
            constexpr std::uint32_t kFrames = 5;  // (every slot, and the picture's size settled)
            for (std::uint32_t f = 0; f < kFrames; ++f) {
                if (f == 0) dev.clear_image(white, clear), dev.sample(white);  // (in the slot the core keeps open)
                gsr->draw(replica, band(200, 230, 5, 0, 0, 255));
                gsr->draw(replica, band(240, 260, 20, 255, 255, 255));
                gs::Primitive mark;
                mark.type = core::kScene, mark.group = f, mark.st = state(kCut);
                gsr->draw(replica, mark);
                gsr->draw(replica, band(270, 290, 5, 0, 255, 0));
                gsr->draw(replica, band(300, 320, 20, 255, 0, 255));
                gsr->draw(replica, band(263, 268, 12, 255, 255, 0, false));
                gsr->draw(replica, band(292, 298, 8, 0, 255, 255, false));
                gsr->vsync(replica, crtc);
            }
            check(game.prepared == std::vector<std::uint32_t>{0, 1, 2, 3, 4} && game.drawn == game.prepared && game.good, "each marker prepared and drawn once, in order");
            check(game.last.x0 == 2048 - kW / 2 && game.last.y0 == 2048 - kH / 2 && game.last.clip_w == game.last.w &&
                      game.last.clip_h == static_cast<std::uint32_t>(kCut * game.last.sy + 0.5f),
                  "where it goes");
            gs::Primitive nowhere;
            nowhere.type = core::kScene, nowhere.group = 9, nowhere.st = state(kCut), nowhere.st.frame = 0;
            gsr->draw(replica, nowhere);
            check(game.prepared.back() == 9 && game.last.w == 0 && game.drawn.back() == 4, "a marker with no target: prepared, not drawn");
            gsr->vsync(replica, crtc);
            game.world = nullptr;
            dev.wait_idle();

            std::ifstream f(out + "/picture_" + std::to_string(kFrames) + ".ppm", std::ios::binary);
            std::string magic;
            int w = 0, h = 0, most = 0;
            f >> magic >> w >> h >> most;
            f.get();
            const std::vector<char> px{std::istreambuf_iterator<char>(f), {}};
            std::printf("[scene_marker] %dx%d\n", w, h);
            const auto is = [&](int x, int y, int r, int g, int b) {
                const std::size_t i = 3 * (static_cast<std::size_t>(y * h / kH) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x * w / kW));
                if (i + 2 >= px.size()) return false;
                const int c[3] = {static_cast<unsigned char>(px[i]), static_cast<unsigned char>(px[i + 1]), static_cast<unsigned char>(px[i + 2])};
                const bool ok = std::abs(c[0] - r) < 3 && std::abs(c[1] - g) < 3 && std::abs(c[2] - b) < 3;
                if (!ok) std::printf("[scene_marker]   at %d %d: %d %d %d, not %d %d %d\n", x, y, c[0], c[1], c[2], r, g, b);
                return ok;
            };
            check(is(235, 224, 255, 0, 0) && is(325, 224, 255, 0, 0) && is(190, 224, 255, 0, 0), "the scene in the picture");
            // (3 at depth 10 of a half picture of 256 x 224, around 256.5, 224.5)
            check(is(181, 224, 255, 0, 0) && is(178, 224, 0, 0, 0) && is(332, 224, 255, 0, 0) && is(335, 224, 0, 0, 0) && is(190, 159, 255, 0, 0) && is(190, 155, 0, 0, 0),
                  "its edges where the GS would put them");
            check(is(215, 224, 0, 0, 255) && is(250, 224, 255, 0, 0) && is(250, 120, 255, 255, 255), "over what is drawn before it and farther, not over what is nearer");
            check(is(280, 224, 0, 255, 0) && is(310, 224, 255, 0, 0) && is(310, 120, 255, 0, 255), "under what is drawn after it and nearer, not under what is farther");
            check(is(295, 224, 0, 255, 255) && is(265, 224, 255, 0, 0) && is(265, 120, 255, 255, 0), "the EE's, by the Z the scene says: over it and under it");
            check(is(235, 270, 255, 0, 0) && is(235, 286, 0, 0, 0) && is(280, 340, 0, 255, 0) && is(310, 286, 255, 0, 255), "inside its scissor, the others inside theirs");
        }
        dev.destroy(white);
    }
    core::set_hooks(nullptr);
    std::printf("[scene_marker] %s\n", g_bad == 0 ? "passed" : "FAILED");
    return g_bad != 0;
}
