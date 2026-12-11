// tests/gs/g3_live.cpp: docs/gs.md section 12, G3 step 2. Linked into a scratch rac2-boot (tests/gs/g3_live.patch, never into
// rac2 itself): rac2's own replica hands this the input the capture records (section 11) as it plays -- its gif calls, its reads,
// its vsyncs -- and the engine's replica and core, on a Vulkan device of their own, draw it alongside rac2's GS. At every vsync
// of the window the engine's core publishes its picture as rac2's does; G3E_DUMP_PICTURE=<dir> writes them (the engine's core
// reads the G3E_ prefix here), RAC2_DUMP_PICTURE=<dir> rac2's, and tests/gs/g3_pictures.py compares the two.
// Env: G3_LIVE_FROM=<vsync> (the window's first; unset: off), G3_LIVE_VSYNCS=<n> (120), G3_LIVE_SHADERS=<the facade's SPIR-V
// dir, run_g2b.sh's fsh>, G3_LIVE_GPU=<part of the device's name>, G3_LIVE_DROP=<n> (the negative control: every n-th gif call
// not given to the engine), G3_LIVE_SHOW=1 (a window: the engine's GS drawn on the window renderer's device and shown in
// place of rac2's, from its first picture on; with G3_LIVE_FROM=0 and G3_LIVE_VSYNCS large, the game played through it).
// Plain types only at the seam: this file sees none of rac2's headers.
#include "g3_engine.h"

#include <rac/gs_gpu/gs_hooks.h>

#include <cstdio>
#include <fstream>
#include <iterator>

// rac2's own (linked into its rac2-boot): what the engine's core asks its game for, answered as rac2's core is
namespace rac2::vu1 {
std::uint64_t program_hash(std::uint32_t prog);
}
namespace rac2::gs {
float hud_squeeze();
}
namespace rac2::mrp {  // (G3_LIVE_STATE=1: printed at the window's start, what rac2's core is told of the MRP)
int chain_2d_mode();
int tfrag_mode();
extern bool g_tfrag_gpu;
int moby_draw_mode();
bool world_native_on();
bool texture_assets_start();
bool world_assets_start();
}

namespace {

namespace A = rac::gs;

// The engine core's hooks, from rac2: its VU1 programs' hashes (the moby and tfrag programs' primitives), its HUD's squeeze.
// rac2's primitive marks (the effects', the substituted chains') stay unknown: its replica's, not the engine's (G4).
struct Rac2Hooks : rac::gs_gpu::Hooks {
    std::uint64_t program_hash(std::uint32_t page) override { return rac2::vu1::program_hash(page); }
    float hud_squeeze() override { return rac2::gs::hud_squeeze(); }
};
constexpr std::size_t kVram = 4u << 20;

struct Live {
    long from = -1, vsyncs = 120, drop = 0;
    long vs = 0, done = 0, gifs = 0, reads = 0, read_diff = 0, dropped = 0;
    bool on = false, over = false, adopted = false;
    std::mutex pic_mu;  // (picture(): the window's thread)
    std::unique_ptr<rac::gs_gpu::GsRenderer> core;
    std::unique_ptr<g3e::EngineSide> eng;
    std::vector<std::uint8_t> rb;

    Live() {
        if (const char* f = std::getenv("G3_LIVE_FROM")) from = std::atol(f);
        if (const char* n = std::getenv("G3_LIVE_VSYNCS")) vsyncs = std::atol(n);
        if (const char* d = std::getenv("G3_LIVE_DROP")) drop = std::atol(d);
    }
    bool start(const std::uint8_t* vram, const std::uint64_t* regs) {
        const char* dir = std::getenv("G3_LIVE_SHADERS");
        if (dir == nullptr) return fail("G3_LIVE_SHADERS unset");
        for (const char* f : {"gs.vert", "gs.frag", "gs_early.frag", "gs_fetch.frag", "gs_dst.frag"}) {
            std::ifstream in(std::string(dir) + "/" + f + ".spv", std::ios::binary);
            g3e::g_spv.emplace_back(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            if (g3e::g_spv.back().empty()) return fail(std::string("no ") + f + ".spv");
        }
        static Rac2Hooks hooks;
        if (std::getenv("G3_LIVE_NO_HOOKS") == nullptr) rac::gs_gpu::set_hooks(&hooks);
        std::string error;
        if (!adopted && !g3e::g_dev.init(std::getenv("G3_LIVE_GPU"), error)) return fail(error);
        core = g3e::make_engine(error);
        if (!core) return fail(error);
        eng = std::make_unique<g3e::EngineSide>();
        eng->core = core.get();
        // (as rac2's rc_gpu.cpp sets its replica with a GPU backend: consecutive triangles of one state as one primitive; G3_LIVE_RUNS=0 not)
        const char* runs = std::getenv("G3_LIVE_RUNS");
        eng->gs.set_batch_runs(runs == nullptr || std::strcmp(runs, "0") != 0);
        std::memcpy(eng->gs.vram(), vram, kVram);
        eng->gs.regs_set(regs);
        if (std::getenv("G3_LIVE_STATE") != nullptr)
            std::fprintf(stderr, "[g3-live] rac2's MRP state: chain_2d %d tfrag %d (gpu %d) moby_draw %d world_native %d texture_assets %d world_assets %d\n",
                         rac2::mrp::chain_2d_mode(), rac2::mrp::tfrag_mode(), rac2::mrp::g_tfrag_gpu ? 1 : 0, rac2::mrp::moby_draw_mode(),
                         rac2::mrp::world_native_on() ? 1 : 0, rac2::mrp::texture_assets_start() ? 1 : 0, rac2::mrp::world_assets_start() ? 1 : 0);
        std::fprintf(stderr, "[g3-live] the engine's GS on %s (local read %d), from vsync %ld for %ld\n", g3e::g_dev.name.c_str(),
                     g3e::g_dev.local_read, from, vsyncs);
        return true;
    }
    bool fail(const std::string& why) {
        std::fprintf(stderr, "[g3-live] off: %s\n", why.c_str());
        over = true;
        return false;
    }
    void finish() {
        std::lock_guard<std::mutex> lock(pic_mu);
        std::fprintf(stderr, "[g3-live] done: %ld vsyncs, %ld gif calls (%ld not given: G3_LIVE_DROP), %ld reads, %ld differ\n", done, gifs,
                     dropped, reads, read_diff);
        core.reset();
        eng.reset();
        g3e::g_engine_dev.reset();
        on = false, over = true;
    }
};
Live& live() {
    static Live l;
    return l;
}

}  // namespace

// (rac2's Gs::gif, gs_global() only) a gif call as the capture's 'G' record has it
void g3_live_gif(const std::uint8_t* p, std::uint32_t qwc, int vu, std::uint32_t start, int path) {
    Live& l = live();
    if (!l.on) return;
    ++l.gifs;
    if (l.drop > 0 && l.gifs % l.drop == 0) {
        ++l.dropped;
        return;
    }
    if (!vu && path == 1) start = A::Gs::kGifPath2;  // (as the replay: VIF1's DIRECT, its VU start left as it was)
    l.eng->gs.gif_kicked(p, qwc, vu != 0, start);
}

// (rac2's Gs::read_image, gs_global() only, after it) its `n` quadwords read, the engine's replica's compared
void g3_live_read(const std::uint8_t* got, std::uint32_t qwc, std::uint32_t n) {
    Live& l = live();
    if (!l.on) return;
    l.rb.assign(qwc * 16ull, 0);
    const std::uint32_t m = l.eng->gs.read_image(l.rb.data(), qwc);
    ++l.reads;
    l.read_diff += m != n || std::memcmp(l.rb.data(), got, 16ull * n) != 0;
}

// (rac2's vsync, before its own squeeze_frame) the PCRTC's 7 registers; the memory and registers to start from
void g3_live_vsync(const std::uint8_t* vram, const std::uint64_t* regs, const std::uint64_t* crtc7) {
    Live& l = live();
    if (l.over || l.from < 0) return;
    if (l.on) {
        A::Pcrtc c;
        c.pmode = crtc7[0], c.smode2 = crtc7[1], c.dispfb1 = crtc7[2], c.display1 = crtc7[3], c.dispfb2 = crtc7[4], c.display2 = crtc7[5];
        c.bgcolor = crtc7[6];
        {
            std::lock_guard<std::mutex> lock(l.pic_mu);
            l.core->vsync(l.eng->gs, c);
        }
        if (++l.done >= l.vsyncs) l.finish();
    }
    ++l.vs;
    if (!l.on && !l.over && l.vs >= l.from && l.start(vram, regs)) l.on = true;
}

// (G3_LIVE_SHOW=1, rac2's create_vulkan_gs) the engine's GS on the window renderer's device, its picture shown in rac2's place
bool g3_live_context(VkInstance i, VkPhysicalDevice p, VkDevice d, std::uint32_t fam, VkQueue q, std::mutex* lock, bool local_read) {
    Live& l = live();
    if (l.from < 0) return false;
    g3e::g_dev.adopt(i, p, d, fam, q, lock, local_read);
    l.adopted = true;
    return true;
}
bool g3_live_picture(const void** handle, int* w, int* h, float* v1) {
    Live& l = live();
    std::lock_guard<std::mutex> lock(l.pic_mu);
    if (!l.on || !l.core) return false;
    rac::gs_gpu::GpuPicture pic;
    if (!l.core->picture(pic)) return false;
    *handle = pic.handle, *w = pic.w, *h = pic.h, *v1 = pic.v1;
    return true;
}
// (rac2's G3Show going away, before the window renderer's device does) the engine's GS released
void g3_live_stop() {
    Live& l = live();
    if (l.on) l.finish();
    l.over = true;
}
