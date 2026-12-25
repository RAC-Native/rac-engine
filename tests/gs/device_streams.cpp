// tests/gs/device_streams.cpp: G2b's random scenes (g2_streams.h) through the engine's replica and GS core on a headless
// rac::gpu::Device; each scene's memory and reads as a hash. The same lines on two devices: the two draw the same.
// device_streams <dir of the .spv> <GPU index> <scenes> <seeds> [<scene>: its memory written to memory.bin]
#include <rac/gs/gs_replica.h>
#include <rac/gs_gpu/gs_core.h>
#include <rac/gs_gpu/gs_facade_device.h>

#include "../gpu_vk/headless.h"
#include "g2_streams.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace gs = rac::gs;
namespace core = rac::gs_gpu;
namespace gpu = rac::gpu;

namespace {
constexpr std::size_t kVram = 4u << 20;

std::uint64_t fnv(const std::uint8_t* p, std::size_t n, std::uint64_t h) {
    for (std::size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

struct Side : gs::Hooks {
    gs::Gs g;
    core::GsRenderer& c;
    bool open = false;
    std::uint32_t lo = 0, hi = 0;
    std::uint64_t reads = 0;
    explicit Side(core::GsRenderer& r) : c(r) {
        g.set_hooks(this);
        g.set_primitive_sink([this](gs::Primitive& p) { c.draw(g, p); });
    }
    void upload(std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h) override {
        const auto b = gs::transfer_bytes(bp, bw, psm, x, y, w, h);
        c.upload(g, bp, bw, psm, x, y, w, h);
        open = true, lo = b.first, hi = b.second;
    }
    void upload_done() override {
        if (open && hi > lo) c.upload_bytes(g, lo, g.vram() + lo, hi - lo);
        open = false;
    }
    void store_image(std::uint32_t bp, std::uint32_t bw, std::uint32_t psm) override { c.store(g, bp, bw, psm); }
    void feed(const std::uint8_t* p, std::uint32_t qwc) {
        g.gif(p, qwc);
        while (g.image_read_pending()) {
            std::uint8_t d[16 * 64];
            const std::uint32_t n = g.read_image(d, 64);
            if (n == 0) break;
            reads = fnv(d, 16 * n, reads);
        }
    }
};
}  // namespace

int main(int argc, char** argv) {
    if (argc < 5) return 2;
    const std::string dir = argv[1];
    gpu_test::Headless h;
    std::string error;
    if (!h.init(std::atoi(argv[2]), error)) return std::printf("[streams] no device: %s\n", error.c_str()), 2;
#ifndef RAC_TEST_D3D12
    if (std::getenv("NO_LOCAL_READ") != nullptr) h.c.local_read = false;
#endif
    std::fprintf(stderr, "[streams] on %s\n", h.name.c_str());
    namespace F = core::facade;
    const struct {
        gpu::ShaderId id;
        const char* name;
    } shaders[] = {{F::kVert, "gs.vert"}, {F::kFrag, "gs.frag"}, {F::kEarly, "gs_early.frag"}, {F::kFetch, "gs_fetch.frag"}, {F::kDst, "gs_dst.frag"}};
    std::vector<std::vector<char>> spv;
    for (const auto& s : shaders) {
        std::ifstream f(dir + "/" + s.name + ".spv", std::ios::binary);
        spv.emplace_back(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }
    std::vector<gpu::ShaderBlob> blobs;
    for (std::size_t i = 0; i < spv.size(); ++i)
        blobs.push_back({shaders[i].id, i == 0 ? gpu::ShaderStage::Vertex : gpu::ShaderStage::Fragment, spv[i].data(), spv[i].size()});
    const int scenes = std::atoi(argv[3]), seeds = std::atoi(argv[4]), dump = argc > 5 ? std::atoi(argv[5]) : -1;
    for (int seed = 1; seed <= seeds; ++seed) {
        auto dev = gpu_test::make_device(h);
        auto c = core::create_gs_core(F::make_device(*dev, blobs), error);
        if (!c) return std::printf("[streams] the core: %s\n", error.c_str()), 1;
        auto side = std::make_unique<Side>(*c);
        Gen g(static_cast<std::uint64_t>(seed));
        for (int k = 0; k < scenes; ++k) {
            Stream st;
            scene(g, st, static_cast<std::uint32_t>(k));
            side->reads = 1469598103934665603ull;
            side->feed(st.q.data(), static_cast<std::uint32_t>(st.qwc()));
            c->sync_all(side->g);
            std::printf("seed %d scene %d: memory %016llx reads %016llx\n", seed, k, static_cast<unsigned long long>(fnv(side->g.vram(), kVram, 1469598103934665603ull)),
                        static_cast<unsigned long long>(side->reads));
            if (k == dump) std::ofstream("memory.bin", std::ios::binary).write(reinterpret_cast<const char*>(side->g.vram()), kVram);
        }
        dev->wait_idle();
        c.reset();
    }
    return 0;
}
