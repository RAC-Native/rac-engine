// tests/gs/caches.cpp: the caches that must not grow for as long as a game runs. The replica's (its TEX0s, the levels stood in for) kept
// small by the testing switches: bounded, the pictures handed out before still whole, those asked for again the same. The core's pool of
// freed textures on a headless Vulkan device: many sizes for a while, then one; its dumped pictures are compared by run_caches.sh with
// those of a run whose pool never gives anything back. caches <dir of the .spv> <GPU index> <picture dir>
// [<MB of device memory> | textures].
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#define private public  // (the caches' sizes)
#include <rac/gs/gs_replica.h>
#undef private
#include <rac/gs_gpu/gs_core.h>
#include <rac/gs_gpu/gs_facade_device.h>
#include <rac/gs_gpu/gs_hooks.h>

#include "../gpu_vk/headless.h"

namespace gs = rac::gs;
namespace core = rac::gs_gpu;
namespace gpu = rac::gpu;

namespace {
int g_bad = 0;
void check(bool ok, const char* what) {
    std::printf("[caches] %s: %s\n", what, ok ? "ok" : "FAILED");
    g_bad += !ok;
}
std::vector<char> file(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
// A PSMCT32 texture's TEX0: 32 x 32 at block `tbp`, its alpha the texture's
std::uint64_t tex0_of(std::uint32_t tbp) { return tbp | std::uint64_t{1} << 14 | std::uint64_t{5} << 26 | std::uint64_t{5} << 30 | std::uint64_t{1} << 34; }

using Image = std::shared_ptr<const gs::TexImage>;

void replica() {
    gs::Gs g;
    for (std::size_t i = 0; i < gs::kVram; ++i) g.vram()[i] = static_cast<std::uint8_t>(i * 2654435761u >> 24);
    std::map<std::uint32_t, std::vector<std::uint32_t>> first;
    std::vector<std::pair<Image, std::uint32_t>> kept;
    std::size_t most = 0;
    bool same = true, ids = true;
    std::map<std::uint32_t, std::uint64_t> id;
    for (int round = 0; round < 3; ++round)
        for (std::uint32_t tbp = 0; tbp < 1000; ++tbp) {
            const Image im = g.texture_at_kick(tex0_of(tbp * 8), 0x80);
            if (round == 0) first[tbp] = im->px, id[tbp] = im->id;
            ids = ids && im->id == id[tbp];
            same = same && im->px == first[tbp];
            if (tbp % 100 == 0) kept.push_back({im, tbp});
            most = std::max(most, g.tex_snaps_.size());
            // (asked twice in a row, a hit; the last one's entry is never the one forgotten under it)
            same = same && g.texture_at_kick(tex0_of(tbp * 8), 0x80) == im;
        }
    check(most <= 64, "the TEX0s bounded (TEX_SNAPS=64)");
    std::uint64_t px = 0;
    for (const auto& [k, s] : g.tex_snaps_) px += s.img != nullptr ? s.img->px.size() : 0;
    check(px == g.tex_snaps_px_, "their texels' count right");
    check(same, "a texture forgotten and asked for again: the same texels");
    // (the GPU core keeps a texture for each id: one more at each return would fill the device's memory)
    check(ids, "the same id too");
    g.write_pixel(0, 5 * 8, 1, 0, 0, 0x12345678u);  // (PSMCT32, the first texel of the sixth)
    const Image changed = g.texture_at_kick(tex0_of(5 * 8), 0x80);
    check(changed->id != id[5] && changed->prev == id[5] && changed->px.front() == 0x12345678u, "forgotten, then its memory changed: a new decode that names the one it replaces");
    bool whole = true;
    for (const auto& [im, tbp] : kept) whole = whole && im->px == first[tbp];
    check(whole, "the images held by a primitive outlive their entries");

    // the levels stood in for, each from a new decode of the next level
    std::vector<Image> held;
    std::uint64_t most_px = 0;
    bool right = true;
    for (int i = 0; i < 400; ++i) {
        auto next = std::make_shared<gs::TexImage>();
        next->id = g.new_tex_id(), next->w = next->h = 16;
        next->px.assign(256, static_cast<std::uint32_t>(i) * 0x01010101u);
        const Image a = g.absent_level(next, tex0_of(0), 0x80);
        right = right && a->w == 32 && a->h == 32 && a->px.front() == next->px.front() && a->px.back() == next->px.back() && g.absent_level(next, tex0_of(0), 0x80) == a;
        if (i % 40 == 0) held.push_back(a);
        most_px = std::max(most_px, g.absent_px_);
    }
    px = 0;
    for (const auto& [k, e] : g.absent_) px += e.img->px.size();
    check(most_px <= 32768 + 1024 && px == g.absent_px_, "the levels stood in for bounded (TEX_ABSENT_PX=32768)");
    for (std::size_t i = 0; i < held.size(); ++i) right = right && held[i]->px.front() == static_cast<std::uint32_t>(i * 40) * 0x01010101u;
    check(right, "each the next level's texels, held or asked for again");
    // (forgotten and made again: the same texture for the drawing, which else keeps one more each time)
    auto next = std::make_shared<gs::TexImage>();
    next->id = g.new_tex_id(), next->w = next->h = 16;
    next->px.assign(256, 0x80402010u);
    const std::uint64_t a = g.absent_level(next, tex0_of(0), 0x80)->id;
    g.absent_.clear(), g.absent_px_ = 0;
    check(g.absent_level(next, tex0_of(0), 0x80)->id == a && a != next->id, "one forgotten and made again: the same id");
}

constexpr int kW = 512, kH = 448;

gs::Primitive sprite(int i, int size_w, int size_h, std::uint64_t id) {
    auto t = std::make_shared<gs::TexImage>();
    t->id = id, t->w = size_w, t->h = size_h;
    t->px.assign(static_cast<std::size_t>(size_w) * size_h, 0x80000000u | static_cast<std::uint32_t>(id * 2654435761u >> 8));
    gs::Primitive p;
    p.type = 6;
    p.st.prim = 6 | 1 << 4 | 1 << 8;  // (textured, UV)
    p.st.tex0 = tex0_of(0x3000) | std::uint64_t{1} << 35;  // (decal; clear of the frame, which the core would read it from)
    p.st.frame = std::uint64_t{kW / 64} << 16;
    p.st.zbuf = 0x1c0 | std::uint64_t{1} << 32;
    p.st.scissor = std::uint64_t{kW - 1} << 16 | std::uint64_t{kH - 1} << 48;
    p.st.test = 1u << 16 | 1u << 17;
    p.tex = t;
    for (int k = 0; k < 2; ++k) {
        gs::Vertex v;
        v.x = static_cast<float>(i % 8 * 64 + k * 64), v.y = static_cast<float>(i / 8 * 64 + k * 64);
        v.u = static_cast<float>(k * size_w), v.v = static_cast<float>(k * size_h);
        v.r = v.g = v.b = v.a = 0x80;
        p.v.push_back(v);
    }
    return p;
}

// (room) the device memory a run may hold, counted at Vulkan's own calls
std::uint64_t g_cap = 0, g_held = 0, g_most = 0, g_refused = 0;
std::unordered_map<VkDeviceMemory, std::uint64_t> g_sizes;
PFN_vkAllocateMemory g_alloc = nullptr;
PFN_vkFreeMemory g_free = nullptr;
VKAPI_ATTR VkResult VKAPI_CALL capped_alloc(VkDevice d, const VkMemoryAllocateInfo* ai, const VkAllocationCallbacks* cb, VkDeviceMemory* m) {
    if (g_held + ai->allocationSize > g_cap) return ++g_refused, VK_ERROR_OUT_OF_DEVICE_MEMORY;
    const VkResult r = g_alloc(d, ai, cb, m);
    if (r == VK_SUCCESS) g_sizes[*m] = ai->allocationSize, g_most = std::max(g_most, g_held += ai->allocationSize);
    return r;
}
VKAPI_ATTR void VKAPI_CALL counted_free(VkDevice d, VkDeviceMemory m, const VkAllocationCallbacks* cb) {
    if (const auto it = g_sizes.find(m); it != g_sizes.end()) g_held -= it->second, g_sizes.erase(it);
    g_free(d, m, cb);
}

// `cap_mb` 0: the pool's frames; else what is drawn for `room` in that much device memory. `textures`: the replica's own instead, counted
int pool(const std::string& dir, int index, const std::string& out, std::uint64_t cap_mb = 0, bool textures = false) {
    setenv("RAC2_DUMP_PICTURE", out.c_str(), 1), setenv("RAC2_DUMP_EVERY", cap_mb != 0 ? "5" : "20", 1);
    gpu_test::Headless vk;
    std::string error;
    if (!vk.init(index, error)) return std::printf("[caches] no Vulkan device: %s\n", error.c_str()), 2;
    std::printf("[caches] on %s\n", vk.name.c_str());
    if (cap_mb != 0) {
        g_cap = cap_mb << 20;
        g_alloc = vkAllocateMemory, g_free = vkFreeMemory;
        vkAllocateMemory = capped_alloc, vkFreeMemory = counted_free;
    }
    namespace F = core::facade;
    const std::pair<gpu::ShaderId, const char*> shaders[] = {{F::kVert, "gs.vert"}, {F::kFrag, "gs.frag"}, {F::kEarly, "gs_early.frag"}, {F::kFetch, "gs_fetch.frag"}, {F::kDst, "gs_dst.frag"}};
    std::vector<std::vector<char>> spv;
    std::vector<gpu::ShaderBlob> blobs;
    spv.reserve(std::size(shaders));
    for (const auto& [id, name] : shaders) {
        spv.push_back(file(dir + "/" + name + ".spv"));
        blobs.push_back({id, std::string(name).ends_with(".vert") ? gpu::ShaderStage::Vertex : gpu::ShaderStage::Fragment, spv.back().data(), spv.back().size()});
    }
    auto dev = rac::vk::create_gpu_device(vk.c);
    auto gsr = core::create_gs_core(F::make_device(*dev, blobs), error);
    if (!gsr) return std::printf("[caches] the core: %s\n", error.c_str()), 1;
    gs::Gs replica;
    gs::Pcrtc crtc;
    crtc.pmode = 1;
    crtc.dispfb1 = std::uint64_t{kW / 64} << 9;
    crtc.display1 = std::uint64_t{kW - 1} << 32 | std::uint64_t{kH - 1} << 44;
    std::uint64_t id = 0;
    if (textures) {
        // 160 TEX0s at every frame for 5 s, the memory of 20 of them changed before each: what is drawn never needs more than 160
        // textures; the core may hold those the GPU is not done with as well
        const auto tbp = [](int i) { return static_cast<std::uint32_t>(0x1000 + i * 32); };
        for (int i = 0; i < 160 * 32 * 256; ++i) replica.vram()[0x1000 * 256 + i] = static_cast<std::uint8_t>(i * 2654435761u >> 24);
        std::uint64_t most = 0;
        for (int f = 0; f < 300; ++f) {
            for (int i = 0; i < 20; ++i)
                for (int x = 0; x < 32; ++x) replica.write_pixel(0, tbp(i * 8), 1, x, f % 32, 0x80000000u | static_cast<std::uint32_t>((f * 32 + x + i) * 2654435761u >> 8));
            for (int i = 0; i < 160; ++i) {
                gs::Primitive p = sprite(i % 56, 32, 32, 1);
                p.st.tex0 = tex0_of(tbp(i)) | std::uint64_t{1} << 35;
                p.tex = replica.texture_at_kick(p.st.tex0, 0x80);
                gsr->draw(replica, p);
            }
            gsr->vsync(replica, crtc);
            most = std::max(most, core::g_gs_stats.textures.load());  // (counted every 60 vsyncs)
        }
        dev->wait_idle();
        std::printf("[caches] %llu textures at most in the core, %zu TEX0s held\n", static_cast<unsigned long long>(most), replica.tex_snaps_.size());
        check(most >= 160 && most <= 320, "the core's textures: those drawn");
        return g_bad != 0;
    }
    if (cap_mb != 0) {
        // new textures at every frame, none said to replace another (as a decode's whose TEX0 was forgotten): 60 frames of them. The frame
        // drawn into is another at every fourth: a target made while they fill the memory. Then 40 frames that change their targets'
        // width 300 times each, a target made and let go each time
        for (int f = 0; f < 100; ++f) {
            crtc.dispfb1 = std::uint64_t{kW / 64} << 9 | static_cast<std::uint64_t>(f < 60 ? f / 4 % 2 * 0x70 : 0);
            for (int i = 0; i < 56 && f < 60; ++i) {
                gs::Primitive p = sprite(i, 256, 256, ++id);
                p.st.frame |= crtc.dispfb1 & 0x1ff;
                gsr->draw(replica, p);
            }
            for (int i = 0; i < 300 && f >= 60 && f % 10 == 0; ++i) {
                gs::Primitive p = sprite(0, 8, 8, id + 1);
                p.st.frame = std::uint64_t{0x100} | std::uint64_t{static_cast<unsigned>(10 + i % 2)} << 16;
                gsr->draw(replica, p);
            }
            if (f >= 60) gsr->draw(replica, sprite(f % 56, 8, 8, id + 2));
            gsr->vsync(replica, crtc);
        }
        dev->wait_idle();
        std::printf("[caches] %llu MB of device memory at most, %llu allocations refused\n", static_cast<unsigned long long>(g_most >> 20), static_cast<unsigned long long>(g_refused));
        gsr.reset(), dev.reset();
        check(g_held == 0, "all of it given back at the end");
        return g_bad != 0;
    }
    // new textures at every frame, of 40 sizes; then of one, the others' images left in the pool; then of the 40 again
    for (int f = 0; f < 1080; ++f) {
        const bool many = f < 240 || f >= 960;
        for (int i = 0; i < 4; ++i) {
            const int s = many ? (f * 4 + i) % 40 : 0;
            gsr->draw(replica, sprite((f * 4 + i) % 56, 8 << (s % 5), 8 + 4 * (s / 5), ++id));
        }
        gsr->vsync(replica, crtc);
    }
    dev->wait_idle();
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    if (argc > 4 && std::string(argv[4]) == "textures") return pool(argv[1], std::atoi(argv[2]), argv[3], 0, true);
    if (argc > 4) return pool(argv[1], std::atoi(argv[2]), argv[3], static_cast<std::uint64_t>(std::atoi(argv[4])));
    setenv("RAC2_TEX_SNAPS", "64", 1), setenv("RAC2_TEX_ABSENT_PX", "32768", 1);
    replica();
    const int r = pool(argv[1], std::atoi(argv[2]), argv[3]);
    std::printf("[caches] %s\n", g_bad == 0 && r == 0 ? "passed" : "FAILED");
    return r != 0 ? r : g_bad != 0;
}
