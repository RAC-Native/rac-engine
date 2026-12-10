// docs/gs.md, G2b: the GS on the GPU against a reference, fed G2a's streams (g2_streams.h), game-free.
//
// Stage 1 (this file now): the reference itself. rac2's replica with rac2's GPU core (src/render/gs/gs_core.cpp) on rac2's headless
// Vulkan device, wired as rac2's game wires it on one thread (runtime/recomp/rc_gpu.cpp: the primitives to Backend::draw, the
// uploads to upload / upload_bytes, the local -> host transfers to store), next to rac2's replica with gs_raster. What is
// measured:
//   - the reference repeats itself: two runs of a seed leave the same local memory (after sync_all) and read the same transfers;
//   - how far the GPU is from the software GS (the bytes of the local memory and of the transfers that differ: rasterisation,
//     filtering and blending legitimately differ there; a count, not a failure).
// Next stages put the facade's device (rac::gpu::Device, through an adapter) and then the engine's core next to it, compared byte
// for byte.
//
// Built by tests/gs/run_g2b.sh against a git archive of rac2-native-game (never its checkout).
#include <runtime/gs/gs_emu.h>
#include <runtime/gs/gs_raster.h>

#include "render/gs_renderer.h"

#include "g2_streams.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

namespace B = rac2::gs;
constexpr size_t kVram = 4u << 20;  // (the local memory: 4 MiB)

// the replica the GPU core draws for (rac2's hooks are global and carry no replica: null while the raster's replica is fed)
B::Gs* g_core_gs = nullptr;
rac2::render::GsRenderer* g_core = nullptr;
bool g_up_open = false;
uint32_t g_up_lo = 0, g_up_hi = 0;

void on_upload(uint32_t bp, uint32_t bw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    if (g_core_gs == nullptr) return;
    const auto [lo, hi] = B::transfer_bytes(bp, bw, psm, x, y, w, h);
    g_core->upload(*g_core_gs, bp, bw, psm, x, y, w, h);
    g_up_open = true, g_up_lo = lo, g_up_hi = hi;
}
void on_upload_done() {
    if (g_core_gs == nullptr || !g_up_open) return;
    g_up_open = false;
    if (g_up_hi > g_up_lo) g_core->upload_bytes(*g_core_gs, g_up_lo, g_core_gs->vram() + g_up_lo, g_up_hi - g_up_lo);
}
void on_store(uint32_t bp, uint32_t bw, uint32_t psm) {
    if (g_core_gs != nullptr) g_core->store(*g_core_gs, bp, bw, psm);
}

uint64_t fnv(const uint8_t* p, size_t n, uint64_t h = 1469598103934665603ull) {
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

struct Totals {
    uint64_t vram_hash = 1469598103934665603ull, read_hash = 1469598103934665603ull;
    long transfers = 0, prims = 0, reads = 0, read_bytes_diff = 0, scenes = 0, scenes_diff = 0;
    double vram_diff = 0;  // (the local memory's bytes that differ from the raster's, summed over the scenes' ends)
};

// One seed's scenes through both: the GPU core's replica and the raster's.
void run(uint64_t seed, int scenes, Totals& t) {
    std::string error;
    std::unique_ptr<rac2::render::GsRenderer> core = rac2::render::create_headless_vulkan_gs(error);
    if (!core) {
        std::fprintf(stderr, "g2b: no headless Vulkan GS: %s\n", error.c_str());
        std::exit(2);
    }
    B::Gs gc, gr;
    g_core = core.get();
    gc.set_primitive_sink([&](B::Primitive& p) {
        ++t.prims;
        g_core->draw(gc, p);
    });
    gr.set_primitive_sink([&](B::Primitive& p) { B::raster(gr, p); });
    Gen g(seed);
    for (int k = 0; k < scenes; ++k) {
        Stream s;
        scene(g, s, static_cast<uint32_t>(k));
        size_t at = 0;
        const size_t n = s.qwc();
        while (at < n) {
            const size_t len = g.p(60) ? n - at : std::max<size_t>(1, g.u(static_cast<uint32_t>(n - at)) + 1);
            g_core_gs = &gc;
            gc.gif(s.q.data() + 16 * at, static_cast<uint32_t>(len));
            g_core_gs = nullptr;
            gr.gif(s.q.data() + 16 * at, static_cast<uint32_t>(len));
            at += len;
            ++t.transfers;
            while (gc.image_read_pending() || gr.image_read_pending()) {
                uint8_t dc[16 * 64], dr[16 * 64];
                const uint32_t nc = gc.image_read_pending() ? gc.read_image(dc, 64) : 0, nr = gr.image_read_pending() ? gr.read_image(dr, 64) : 0;
                t.read_hash = fnv(dc, 16 * nc, t.read_hash);
                ++t.reads;
                for (uint32_t i = 0; i < 16 * std::min(nc, nr); ++i) t.read_bytes_diff += dc[i] != dr[i];
                if (nc == 0 && nr == 0) break;
            }
        }
        g_core->sync_all(gc);
        size_t d = 0;
        for (size_t i = 0; i < kVram; ++i) d += gc.vram()[i] != gr.vram()[i];
        t.vram_diff += static_cast<double>(d);
        ++t.scenes;
        t.scenes_diff += d != 0;
        t.vram_hash = fnv(gc.vram(), kVram, t.vram_hash);
    }
    g_core = nullptr;
}

}  // namespace

int main(int argc, char** argv) {
    const int scenes = argc > 1 ? std::atoi(argv[1]) : 100;
    const int seeds = argc > 2 ? std::atoi(argv[2]) : 2;
    B::set_upload_hook(on_upload);
    B::set_upload_done_hook(on_upload_done);
    B::set_store_image_hook(on_store);
    Totals a, b;
    for (int sd = 1; sd <= seeds; ++sd) run(static_cast<uint64_t>(sd), scenes, a);
    for (int sd = 1; sd <= seeds; ++sd) run(static_cast<uint64_t>(sd), scenes, b);  // (again: the reference repeats itself)
    const bool same = a.vram_hash == b.vram_hash && a.read_hash == b.read_hash;
    std::printf("g2b: %ld scenes, %ld transfers, %ld primitives drawn on the GPU, %ld local -> host reads\n", a.scenes, a.transfers, a.prims, a.reads);
    std::printf("g2b: the reference run twice: %s (local memory %016llx / %016llx, reads %016llx / %016llx)\n", same ? "the same" : "DIFFERENT",
                (unsigned long long)a.vram_hash, (unsigned long long)b.vram_hash, (unsigned long long)a.read_hash, (unsigned long long)b.read_hash);
    std::printf("g2b: against gs_raster (informative): %ld of %ld scenes' memory differ, %.0f bytes a scene on average; %ld transfer bytes\n",
                a.scenes_diff, a.scenes, a.vram_diff / std::max(1L, a.scenes), a.read_bytes_diff);
    return same ? 0 : 1;
}
