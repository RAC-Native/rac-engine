// docs/gs.md, G2b: the GS on the GPU against a reference, fed G2a's streams (g2_streams.h), game-free.
//
// Four replicas take the same GIF data, each wired as rac2's game wires its GS on one thread (runtime/recomp/rc_gpu.cpp: the
// primitives to Backend::draw, the uploads to upload / upload_bytes, the local -> host transfers to store):
//   ref     rac2's GPU core (src/render/gs/gs_core.cpp) on rac2's Vulkan device (src/render/vk/vk_gs_device.cpp): the reference;
//   facade  the same core on rac::gpu::Device's Vulkan device through the engine's gs_facade_device.cpp (stage 1), its shaders
//           facade_shaders.py's;
//   engine  the engine's replica (rac::gs) and core (rac::gs_gpu, the MRP left out) on the same facade device (stage 2);
//   raster  gs_raster (informative: rasterisation, filtering and blending legitimately differ on the GPU).
// Both GPU sides on one VkDevice (ours: rac2's features plus the facade's). Compared after every transfer (what a local -> host
// transfer reads) and at each scene's end (the local memory after sync_all): ref against facade and engine byte for byte; the
// raster counted.
// Then the reference again, from the start: it must repeat itself.
//
// Built by tests/gs/run_g2b.sh against a git archive of rac2-native-game (never its checkout), everything on volk.
#include <rac/facade/gpu_device.h>
#include <rac/vk/gpu_vk_device.h>

#include <runtime/gs/gs_emu.h>
#include <runtime/gs/gs_raster.h>

#include "render/gs/gs_core.h"
#include "render/gs_renderer.h"
#include "render/vk/vk_context.h"

#include <rac/gs/gs_replica.h>
#include <rac/gs_gpu/gs_core.h>
#include <rac/gs_gpu/gs_facade_device.h>

#include "g2_streams.h"
#include "g3_engine.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace rac2::render {
std::unique_ptr<GsRenderer> create_vulkan_gs(const VkContext& c, std::string& error);  // (vk_gs_device.cpp)
}
namespace rac2::render::facade {  // (rac2_facade_device.cpp: the engine's device source, for rac2's GsDevice)
struct Options {  // (gs_facade_device.h's)
    int picture_rows = -1;
};
std::unique_ptr<GsDevice> make_device(rac::gpu::Device& d, std::vector<rac::gpu::ShaderBlob> blobs, Options opt = {});
}

namespace {

namespace B = rac2::gs;
using namespace g3e;
constexpr size_t kVram = 4u << 20;  // (the local memory: 4 MiB)


std::unique_ptr<rac2::render::GsRenderer> make_ref(std::string& error) {
    rac2::render::VkContext c;
    c.instance = g_dev.instance, c.physical = g_dev.physical, c.device = g_dev.device, c.queue_family = g_dev.family, c.queue = g_dev.queue;
    c.queue_mutex = &g_dev.m;
    c.local_read = g_dev.local_read;
    return rac2::render::create_vulkan_gs(c, error);
}
std::unique_ptr<rac::gpu::Device> g_facade_dev;
std::unique_ptr<rac2::render::GsRenderer> make_facade(std::string& error) {
    g_facade_dev = facade_device(error);
    if (!g_facade_dev) return nullptr;
    return rac2::render::create_gs_core(rac2::render::facade::make_device(*g_facade_dev, facade_shaders()), error);
}


// ---- the replicas, wired one at a time (rac2's hooks are global and carry no replica) ----
struct Side {
    B::Gs gs;
    rac2::render::GsRenderer* core = nullptr;  // (null: gs_raster)
    bool up_open = false;
    uint32_t up_lo = 0, up_hi = 0;
    std::vector<uint8_t> reads;  // (this transfer's local -> host bytes)
};
Side* g_cur = nullptr;
std::vector<B::Primitive> g_last_prims;  // (G2B_EACH: the reference's primitives of the transfer)
void on_upload(uint32_t bp, uint32_t bw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    if (g_cur == nullptr || g_cur->core == nullptr) return;
    g3e::CoreTime ct(0, 1);
    const auto [lo, hi] = B::transfer_bytes(bp, bw, psm, x, y, w, h);
    g_cur->core->upload(g_cur->gs, bp, bw, psm, x, y, w, h);
    g_cur->up_open = true, g_cur->up_lo = lo, g_cur->up_hi = hi;
}
void on_upload_done() {
    if (g_cur == nullptr || g_cur->core == nullptr || !g_cur->up_open) return;
    g_cur->up_open = false;
    g3e::CoreTime ct(0, 1);
    if (g_cur->up_hi > g_cur->up_lo) g_cur->core->upload_bytes(g_cur->gs, g_cur->up_lo, g_cur->gs.vram() + g_cur->up_lo, g_cur->up_hi - g_cur->up_lo);
}
void on_store(uint32_t bp, uint32_t bw, uint32_t psm) {
    g3e::CoreTime ct(0, 2);
    if (g_cur != nullptr && g_cur->core != nullptr) g_cur->core->store(g_cur->gs, bp, bw, psm);
}
void feed(Side& s, const uint8_t* p, uint32_t qwc) {
    g_cur = &s;
    s.gs.gif(p, qwc);
    s.reads.clear();
    while (s.gs.image_read_pending()) {
        uint8_t d[16 * 64];
        const uint32_t n = s.gs.read_image(d, 64);
        if (n == 0) break;
        s.reads.insert(s.reads.end(), d, d + 16 * n);
    }
    g_cur = nullptr;
}
Side* g_ref_side = nullptr;
void wire(Side& s) {
    s.gs.set_primitive_sink([&s](B::Primitive& p) {
        if (&s == g_ref_side && std::getenv("G2B_EACH") != nullptr) g_last_prims.push_back(p);
        g3e::CoreTime ct(0);
        if (s.core != nullptr) s.core->draw(s.gs, p);
        else B::raster(s.gs, p);
    });
}

uint64_t fnv(const uint8_t* p, size_t n, uint64_t h = 1469598103934665603ull) {
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}
size_t differ(const uint8_t* a, const uint8_t* b, size_t n) {
    size_t d = 0;
    for (size_t i = 0; i < n; ++i) d += a[i] != b[i];
    return d;
}

struct Totals {
    long scenes = 0, transfers = 0, reads = 0;
    long read_diff = 0, scene_diff = 0, first_seed = -1, first_scene = -1;  // ref against facade
    double bytes_diff = 0;
    long e_read_diff = 0, e_scene_diff = 0, e_first_seed = -1, e_first_scene = -1;  // ref against the engine's core
    double e_bytes_diff = 0;
    long raster_scenes = 0;  // ref against the raster: the scenes whose memory differs
    uint64_t hash = 1469598103934665603ull;  // the reference's memory, each scene
};

void run(uint64_t seed, int scenes, Totals& t, bool facade) {
    std::string error;
    Side ref, fac, ras;
    auto rc = make_ref(error);
    if (!rc) std::fprintf(stderr, "g2b: the reference: %s\n", error.c_str()), std::exit(2);
    std::unique_ptr<rac2::render::GsRenderer> fc;
    std::unique_ptr<rac::gs_gpu::GsRenderer> ec;
    EngineSide eng;
    if (facade) {
        fc = make_facade(error);
        if (!fc) std::fprintf(stderr, "g2b: the facade's core: %s\n", error.c_str()), std::exit(2);
        ec = make_engine(error);
        if (!ec) std::fprintf(stderr, "g2b: the engine's core: %s\n", error.c_str()), std::exit(2);
    }
    ref.core = rc.get();
    fac.core = fc.get();
    eng.core = ec.get();
    g_ref_side = &ref;
    for (Side* s : {&ref, &fac, &ras}) wire(*s);
    Gen g(seed);
    for (int k = 0; k < scenes; ++k) {
        Stream st;
        scene(g, st, static_cast<uint32_t>(k));
        size_t at = 0;
        const size_t n = st.qwc();
        while (at < n) {
            const size_t len = g.p(60) ? n - at : std::max<size_t>(1, g.u(static_cast<uint32_t>(n - at)) + 1);
            const uint8_t* p = st.q.data() + 16 * at;
            feed(ref, p, static_cast<uint32_t>(len));
            if (facade) {
                feed(fac, p, static_cast<uint32_t>(len));
                feed(ras, p, static_cast<uint32_t>(len));
                eng.feed(p, static_cast<uint32_t>(len));
                t.reads += !ref.reads.empty();
                if (ref.reads != fac.reads) ++t.read_diff;
                if (ref.reads != eng.reads) ++t.e_read_diff;
            }
            at += len;
            ++t.transfers;
            static const bool each = std::getenv("G2B_EACH") != nullptr;  // (testing: compared after each transfer, the first that differs shown)
            if (facade && each && t.scene_diff == 0 && t.e_scene_diff == 0) {
                ref.core->sync_all(ref.gs);
                fac.core->sync_all(fac.gs);
                ec->sync_all(eng.gs);
                const bool fd = differ(ref.gs.vram(), fac.gs.vram(), kVram) != 0, ed = differ(ref.gs.vram(), eng.gs.vram(), kVram) != 0;
                if (fd || ed) {
                    std::printf("g2b: seed %llu scene %d: the transfer of %zu quadwords from %zu differs (%s); its primitives:\n", (unsigned long long)seed, k, len,
                                at - len, fd && ed ? "facade and engine" : fd ? "facade" : "engine");
                    for (const auto& q : g_last_prims)
                        std::printf("g2b:   type %d prim %llx frame %llx zbuf %llx alpha %llx test %llx fba %llx tex0 %llx tex1 %llx scissor %llx nv %zu tex %d\n", q.type,
                                    (unsigned long long)q.st.prim, (unsigned long long)q.st.frame, (unsigned long long)q.st.zbuf, (unsigned long long)q.st.alpha,
                                    (unsigned long long)q.st.test, (unsigned long long)q.st.fba, (unsigned long long)q.st.tex0, (unsigned long long)q.st.tex1,
                                    (unsigned long long)q.st.scissor, q.v.size(), q.tex != nullptr);
                    std::exit(1);
                }
            }
            g_last_prims.clear();
        }
        ref.core->sync_all(ref.gs);
        t.hash = fnv(ref.gs.vram(), kVram, t.hash);
        ++t.scenes;
        if (!facade) continue;
        fac.core->sync_all(fac.gs);
        const size_t d = differ(ref.gs.vram(), fac.gs.vram(), kVram);
        if (d != 0) {
            if (t.scene_diff == 0) {
                t.first_seed = static_cast<long>(seed), t.first_scene = k;
                // (the first scene that differs: where, by 8 KB page, and a few bytes)
                int shown = 0;
                for (size_t pg = 0; pg < kVram / 8192; ++pg) {
                    const size_t dp = differ(ref.gs.vram() + pg * 8192, fac.gs.vram() + pg * 8192, 8192);
                    if (dp != 0 && shown++ < 12) std::printf("g2b:   page %zu (block %zx): %zu bytes differ\n", pg, pg * 32, dp);
                }
                for (size_t i = 0, n = 0; i < kVram && n < 6; ++i)
                    if (ref.gs.vram()[i] != fac.gs.vram()[i]) std::printf("g2b:   byte %zx: %02x / %02x\n", i, ref.gs.vram()[i], fac.gs.vram()[i]), ++n;
            }
            ++t.scene_diff;
            t.bytes_diff += static_cast<double>(d);
        }
        t.raster_scenes += differ(ref.gs.vram(), ras.gs.vram(), kVram) != 0;
        ec->sync_all(eng.gs);
        if (const size_t de = differ(ref.gs.vram(), eng.gs.vram(), kVram); de != 0) {
            if (t.e_scene_diff == 0) {
                t.e_first_seed = static_cast<long>(seed), t.e_first_scene = k;
                for (size_t i = 0, n = 0; i < kVram && n < 6; ++i)
                    if (ref.gs.vram()[i] != eng.gs.vram()[i]) std::printf("g2b:   engine byte %zx: %02x / %02x\n", i, ref.gs.vram()[i], eng.gs.vram()[i]), ++n;
            }
            ++t.e_scene_diff;
            t.e_bytes_diff += static_cast<double>(de);
        }
    }
    rc.reset();
    fc.reset();
    ec.reset();
    g_facade_dev.reset();
}

// ---- G3 (docs/gs.md section 11): a capture of rac2's own replica input, from a tour (a scratch build of rac2 with the
// capture's records: 'S' memory and registers, 'G' a gif call, 'R' a read, 'V' a vsync, 'E' the end), replayed into the
// reference and the engine's side; their memory compared at every vsync, their reads at every read.
int replay(const char* file) {
    const std::string cmd = std::string("zstd -dc '") + file + "'";
    FILE* in = popen(cmd.c_str(), "r");
    if (in == nullptr) return std::fprintf(stderr, "g3: cannot read %s\n", file), 2;
    auto get = [&](void* p, size_t n) {
        if (std::fread(p, 1, n, in) != n) std::fprintf(stderr, "g3: %s ends early\n", file), std::exit(2);
    };
    std::string error;
    Side ref;
    // (G2B_REF_FACADE=1: rac2's core on the facade's device too, so the time A/B is the cores' alone)
    auto rc = std::getenv("G2B_REF_FACADE") != nullptr ? make_facade(error) : make_ref(error);
    if (!rc) std::fprintf(stderr, "g3: the reference: %s\n", error.c_str()), std::exit(2);
    auto ec = make_engine(error);
    if (!ec) std::fprintf(stderr, "g3: the engine's core: %s\n", error.c_str()), std::exit(2);
    EngineSide eng;
    ref.core = rc.get();
    eng.core = ec.get();
    g_ref_side = nullptr;
    wire(ref);
    long gifs = 0, reads = 0, vsyncs = 0, read_diff = 0, frame_diff = 0, path_odd = 0, first_frame = -1;
    // (the time each side takes, docs/gs-g6.md step 4: its replica and core on the same input and device, the CPU's work and, at
    // each vsync's sync_all, the GPU's wait; per vsync and in all. G2B_ENGINE_FIRST=1: the engine's side runs first each time, for
    // the order's bias)
    using Clock = std::chrono::steady_clock;
    const bool eng_first = std::getenv("G2B_ENGINE_FIRST") != nullptr;
    double t_ref = 0, t_eng = 0, v_ref = 0, v_eng = 0;
    std::vector<double> per_ref, per_eng;
    auto timed = [](double& acc, auto&& f) {
        const auto t0 = Clock::now();
        f();
        acc += std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    };
    double bytes = 0, qwcs = 0;
    std::vector<uint8_t> data, ra, rb;
    for (bool end = false; !end;) {
        char k;
        get(&k, 1);
        switch (k) {
        case 'S': {
            get(ref.gs.vram(), kVram);
            std::memcpy(eng.gs.vram(), ref.gs.vram(), kVram);
            uint64_t r[B::Gs::kRegs];
            static_assert(sizeof r == sizeof(uint64_t) * A::Gs::kRegs);
            get(r, sizeof r);
            ref.gs.regs_set(r);
            eng.gs.regs_set(r);
            break;
        }
        case 'G': {
            uint32_t qwc, start;
            uint8_t vu, path;
            get(&qwc, 4), get(&vu, 1), get(&start, 4), get(&path, 1);
            data.resize(qwc * 16ull);
            get(data.data(), data.size());
            // (VIF1's DIRECT inside rac2's replica sets PATH2 itself, its VU start left as it was: replayed as a PATH2 kick)
            if (!vu && path == 1) start = B::Gs::kGifPath2;
            path_odd += path != ((!vu && start == B::Gs::kGifPath2) ? 1 : 2);
            auto a = [&] { g_cur = &ref, ref.gs.gif_kicked(data.data(), qwc, vu != 0, start), g_cur = nullptr; };
            auto b = [&] { eng.gs.gif_kicked(data.data(), qwc, vu != 0, start); };
            if (eng_first) timed(v_eng, b), timed(v_ref, a);
            else timed(v_ref, a), timed(v_eng, b);
            ++gifs, qwcs += qwc;
            break;
        }
        case 'R': {
            uint32_t qwc;
            get(&qwc, 4);
            ra.assign(qwc * 16ull, 0), rb.assign(qwc * 16ull, 0);
            uint32_t na = 0, nb = 0;
            auto a = [&] { g_cur = &ref, na = ref.gs.read_image(ra.data(), qwc), g_cur = nullptr; };
            auto b = [&] { nb = eng.gs.read_image(rb.data(), qwc); };
            if (eng_first) timed(v_eng, b), timed(v_ref, a);
            else timed(v_ref, a), timed(v_eng, b);
            ++reads;
            read_diff += na != nb || std::memcmp(ra.data(), rb.data(), 16ull * na) != 0;
            break;
        }
        case 'V': {
            uint64_t c7[7];
            get(c7, sizeof c7);
            auto a = [&] { g3e::CoreTime ct(0, 3); rc->sync_all(ref.gs); };
            auto b = [&] { g3e::CoreTime ct(1, 3); ec->sync_all(eng.gs); };
            if (eng_first) timed(v_eng, b), timed(v_ref, a);
            else timed(v_ref, a), timed(v_eng, b);
            per_ref.push_back(v_ref), per_eng.push_back(v_eng), t_ref += v_ref, t_eng += v_eng, v_ref = v_eng = 0;
            if (const size_t d = differ(ref.gs.vram(), eng.gs.vram(), kVram); d != 0) {
                if (frame_diff == 0) {
                    first_frame = vsyncs;
                    int shown = 0;
                    for (size_t pg = 0; pg < kVram / 8192; ++pg) {
                        const size_t dp = differ(ref.gs.vram() + pg * 8192, eng.gs.vram() + pg * 8192, 8192);
                        if (dp != 0 && shown++ < 8) std::printf("g3:   frame %ld page %zu (block %zx): %zu bytes differ\n", vsyncs, pg, pg * 32, dp);
                    }
                }
                ++frame_diff, bytes += static_cast<double>(d);
            }
            ++vsyncs;
            break;
        }
        case 'E':
            end = true;
            break;
        default:
            std::fprintf(stderr, "g3: %s: record '%c' unknown\n", file, k);
            std::exit(2);
        }
    }
    pclose(in);
    std::printf("g3: %s: %ld vsyncs, %ld gif calls (%.0f quadwords), %ld reads%s\n", file, vsyncs, gifs, qwcs, reads,
                path_odd != 0 ? " (paths not as the starts say!)" : "");
    std::printf("g3: the engine's replica and core against rac2's: %s", frame_diff == 0 && read_diff == 0 ? "the same\n" : "");
    if (frame_diff != 0 || read_diff != 0)
        std::printf("%ld frames' memory differ (%.0f bytes each on average, the first frame %ld), %ld reads differ\n", frame_diff,
                    bytes / std::max(1L, frame_diff), first_frame, read_diff);
    auto pct = [](std::vector<double> v, double q) {
        if (v.empty()) return 0.0;
        std::sort(v.begin(), v.end());
        return v[std::min(v.size() - 1, static_cast<size_t>(q * static_cast<double>(v.size())))];
    };
    std::printf("g3: time (%s first): rac2's %.1f ms (a vsync's median %.3f, p95 %.3f), the engine's %.1f ms (median %.3f, p95 %.3f): "
                "%.3fx\n", eng_first ? "the engine's" : "rac2's", t_ref, pct(per_ref, 0.5), pct(per_ref, 0.95), t_eng, pct(per_eng, 0.5),
                pct(per_eng, 0.95), t_ref > 0 ? t_eng / t_ref : 0.0);
    if (g3e::g_split)
        std::printf("g3: of which the core (draws, transfers, the vsyncs' sync_all): rac2's %.1f ms, the engine's %.1f ms; the replica "
                    "and the rest: rac2's %.1f ms, the engine's %.1f ms\n", g3e::g_core_ms[0], g3e::g_core_ms[1], t_ref - g3e::g_core_ms[0],
                    t_eng - g3e::g_core_ms[1]);
    if (g3e::g_split)
        std::printf("g3: the core by kind, rac2's / the engine's: draws %.1f / %.1f ms, uploads %.1f / %.1f, stores %.1f / %.1f, sync_all "
                    "%.1f / %.1f\n", g3e::g_cat_ms[0][0], g3e::g_cat_ms[1][0], g3e::g_cat_ms[0][1], g3e::g_cat_ms[1][1], g3e::g_cat_ms[0][2],
                    g3e::g_cat_ms[1][2], g3e::g_cat_ms[0][3], g3e::g_cat_ms[1][3]);
    rc.reset();
    ec.reset();
    return frame_diff == 0 && read_diff == 0 && path_odd == 0 ? 0 : 1;
}

std::vector<char> load(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

}  // namespace

static int g2b_main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "g2b <facade shaders dir> [scenes] [seeds] | <dir> --replay <capture.zst>...\n");
        return 2;
    }
    const std::string dir = argv[1];
    const int scenes = argc > 2 ? std::atoi(argv[2]) : 100;
    const int seeds = argc > 3 ? std::atoi(argv[3]) : 2;
    for (const char* f : {"gs.vert", "gs.frag", "gs_early.frag", "gs_fetch.frag", "gs_dst.frag"}) {
        g_spv.push_back(load(dir + "/" + f + ".spv"));
        if (g_spv.back().empty()) std::fprintf(stderr, "g2b: no %s.spv in %s\n", f, dir.c_str()), std::exit(2);
    }
    std::string error;
    if (!g_dev.init(std::getenv("RAC2_GPU"), error)) {
        std::fprintf(stderr, "g2b: %s\n", error.c_str());
        return 2;
    }
    std::printf("g2b: on %s (local read %d)\n", g_dev.name.c_str(), g_dev.local_read);
    B::set_upload_hook(on_upload);
    B::set_upload_done_hook(on_upload_done);
    B::set_store_image_hook(on_store);
    if (argc > 3 && std::strcmp(argv[2], "--replay") == 0) {
        int r = 0;
        for (int i = 3; i < argc; ++i) r |= replay(argv[i]);
        return r;
    }
    Totals a, b;
    for (int sd = 1; sd <= seeds; ++sd) run(static_cast<uint64_t>(sd), scenes, a, true);
    for (int sd = 1; sd <= seeds; ++sd) run(static_cast<uint64_t>(sd), scenes, b, false);  // (the reference again)
    const bool repeat = a.hash == b.hash, same = a.scene_diff == 0 && a.read_diff == 0, e_same = a.e_scene_diff == 0 && a.e_read_diff == 0;
    std::printf("g2b: %ld scenes, %ld transfers (%ld local -> host reads)\n", a.scenes, a.transfers, a.reads);
    std::printf("g2b: the reference run twice: %s\n", repeat ? "the same" : "DIFFERENT");
    std::printf("g2b: rac2's core on the facade against it: %s", same ? "the same\n" : "");
    if (!same)
        std::printf("%ld scenes' memory differ (%.0f bytes each on average; the first: seed %ld scene %ld), %ld reads differ\n", a.scene_diff,
                    a.bytes_diff / std::max(1L, a.scene_diff), a.first_seed, a.first_scene, a.read_diff);
    std::printf("g2b: the engine's core on the facade against it: %s", e_same ? "the same\n" : "");
    if (!e_same)
        std::printf("%ld scenes' memory differ (%.0f bytes each on average; the first: seed %ld scene %ld), %ld reads differ\n", a.e_scene_diff,
                    a.e_bytes_diff / std::max(1L, a.e_scene_diff), a.e_first_seed, a.e_first_scene, a.e_read_diff);
    std::printf("g2b: gs_raster against it (informative): %ld of %ld scenes' memory differ\n", a.raster_scenes, a.scenes);
    return repeat && same && e_same ? 0 : 1;
}

int main(int argc, char** argv) {
    const int r = g2b_main(argc, argv);
    g_dev.destroy();  // (before static exit: the validation layer)
    return r;
}
