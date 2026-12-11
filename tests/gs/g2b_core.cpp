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
std::unique_ptr<GsDevice> make_device(rac::gpu::Device& d, std::vector<rac::gpu::ShaderBlob> blobs);
}

namespace {

namespace B = rac2::gs;
constexpr size_t kVram = 4u << 20;  // (the local memory: 4 MiB)

// ---- one device for both ----
struct Device {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t family = 0;
    bool local_read = false;
    std::mutex m;
    std::string name;
    bool init(const char* want, std::string& error) {
        if (volkInitialize() != VK_SUCCESS) return error = "no Vulkan loader", false;
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "rac-engine g2b", 0, nullptr, 0, VK_API_VERSION_1_3};
        VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ici.pApplicationInfo = &app;
        if (vkCreateInstance(&ici, nullptr, &instance) != VK_SUCCESS) return error = "vkCreateInstance failed", false;
        volkLoadInstance(instance);
        uint32_t n = 0;
        vkEnumeratePhysicalDevices(instance, &n, nullptr);
        std::vector<VkPhysicalDevice> pds(n);
        vkEnumeratePhysicalDevices(instance, &n, pds.data());
        for (VkPhysicalDevice pd : pds) {
            VkPhysicalDeviceProperties p;
            vkGetPhysicalDeviceProperties(pd, &p);
            if (p.apiVersion < VK_API_VERSION_1_3 || (want != nullptr && std::strstr(p.deviceName, want) == nullptr)) continue;
            physical = pd;
            name = p.deviceName;
            break;
        }
        if (physical == VK_NULL_HANDLE) return error = std::string("no Vulkan 1.3 GPU named ") + (want ? want : "(any)"), false;
        uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qf(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &qn, qf.data());
        for (family = 0; family < qn && !(qf[family].queueFlags & VK_QUEUE_GRAPHICS_BIT); ++family) {}
        uint32_t en = 0;
        vkEnumerateDeviceExtensionProperties(physical, nullptr, &en, nullptr);
        std::vector<VkExtensionProperties> ex(en);
        vkEnumerateDeviceExtensionProperties(physical, nullptr, &en, ex.data());
        auto has = [&](const char* e) {
            for (auto& x : ex)
                if (std::strcmp(x.extensionName, e) == 0) return true;
            return false;
        };
        std::vector<const char*> dexts;
        // (rac2's vk_headless.cpp features, plus the facade's synchronization2)
        VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        f13.dynamicRendering = f13.synchronization2 = f13.shaderDemoteToHelperInvocation = VK_TRUE;  // (rac2's shaders demote)
        VkPhysicalDeviceFeatures supported{};
        vkGetPhysicalDeviceFeatures(physical, &supported);
        VkPhysicalDeviceFeatures features{};
        features.dualSrcBlend = supported.dualSrcBlend;
        features.vertexPipelineStoresAndAtomics = supported.vertexPipelineStoresAndAtomics;
        features.shaderClipDistance = supported.shaderClipDistance;
        features.pipelineStatisticsQuery = supported.pipelineStatisticsQuery;
        VkPhysicalDeviceDynamicRenderingLocalReadFeaturesKHR lr{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_LOCAL_READ_FEATURES_KHR};
        if (has(VK_KHR_DYNAMIC_RENDERING_LOCAL_READ_EXTENSION_NAME) && std::getenv("RAC2_NO_LOCAL_READ") == nullptr) {
            VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &lr, {}};
            vkGetPhysicalDeviceFeatures2(physical, &f2);
            if (lr.dynamicRenderingLocalRead) dexts.push_back(VK_KHR_DYNAMIC_RENDERING_LOCAL_READ_EXTENSION_NAME), f13.pNext = &lr, local_read = true;
        }
        const float pri = 1.0f;
        VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, family, 1, &pri};
        VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        dci.pNext = &f13;
        dci.pEnabledFeatures = &features;
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
        dci.enabledExtensionCount = static_cast<uint32_t>(dexts.size());
        dci.ppEnabledExtensionNames = dexts.data();
        if (vkCreateDevice(physical, &dci, nullptr, &device) != VK_SUCCESS) return error = name + ": vkCreateDevice failed", false;
        volkLoadDevice(device);
        vkGetDeviceQueue(device, family, 0, &queue);
        return true;
    }
    ~Device() {
        if (device) vkDestroyDevice(device, nullptr);
        if (instance) vkDestroyInstance(instance, nullptr);
    }
};
Device g_dev;
std::vector<std::vector<char>> g_spv;  // (the facade's shaders' SPIR-V)

std::unique_ptr<rac2::render::GsRenderer> make_ref(std::string& error) {
    rac2::render::VkContext c;
    c.instance = g_dev.instance, c.physical = g_dev.physical, c.device = g_dev.device, c.queue_family = g_dev.family, c.queue = g_dev.queue;
    c.queue_mutex = &g_dev.m;
    c.local_read = g_dev.local_read;
    return rac2::render::create_vulkan_gs(c, error);
}
std::unique_ptr<rac::gpu::Device> facade_device(std::string& error) {
    rac::vk::GpuContext c;
    c.instance = g_dev.instance, c.physical = g_dev.physical, c.device = g_dev.device, c.queue_family = g_dev.family, c.queue = g_dev.queue;
    c.queue_mutex = &g_dev.m;
    c.local_read = g_dev.local_read;
    auto d = rac::vk::create_gpu_device(c);
    if (!d) error = "no facade device";
    return d;
}
std::vector<rac::gpu::ShaderBlob> facade_shaders() {
    using rac::gpu::ShaderStage;
    namespace F = rac::gs_gpu::facade;
    return {
        {F::kVert, ShaderStage::Vertex, g_spv[0].data(), g_spv[0].size(), "main", {1, 1, 1}},
        {F::kFrag, ShaderStage::Fragment, g_spv[1].data(), g_spv[1].size(), "main", {1, 1, 1}},
        {F::kEarly, ShaderStage::Fragment, g_spv[2].data(), g_spv[2].size(), "main", {1, 1, 1}},
        {F::kFetch, ShaderStage::Fragment, g_spv[3].data(), g_spv[3].size(), "main", {1, 1, 1}},
        {F::kDst, ShaderStage::Fragment, g_spv[4].data(), g_spv[4].size(), "main", {1, 1, 1}},
    };
}
std::unique_ptr<rac::gpu::Device> g_facade_dev, g_engine_dev;
std::unique_ptr<rac2::render::GsRenderer> make_facade(std::string& error) {
    g_facade_dev = facade_device(error);
    if (!g_facade_dev) return nullptr;
    return rac2::render::create_gs_core(rac2::render::facade::make_device(*g_facade_dev, facade_shaders()), error);
}
std::unique_ptr<rac::gs_gpu::GsRenderer> make_engine(std::string& error) {
    g_engine_dev = facade_device(error);
    if (!g_engine_dev) return nullptr;
    return rac::gs_gpu::create_gs_core(rac::gs_gpu::facade::make_device(*g_engine_dev, facade_shaders()), error);
}

// ---- the engine's side: its replica's hooks carry the transfers to its core (as rac2's global hooks do on the others) ----
namespace A = rac::gs;
struct EngineSide : A::Hooks {
    A::Gs gs;
    rac::gs_gpu::GsRenderer* core = nullptr;
    bool up_open = false;
    uint32_t up_lo = 0, up_hi = 0;
    std::vector<uint8_t> reads;
    EngineSide() {
        gs.set_hooks(this);
        gs.set_primitive_sink([this](A::Primitive& p) {
            if (core != nullptr) core->draw(gs, p);
        });
    }
    void upload(uint32_t bp, uint32_t bw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h) override {
        if (core == nullptr) return;
        const auto [lo, hi] = A::transfer_bytes(bp, bw, psm, x, y, w, h);
        core->upload(gs, bp, bw, psm, x, y, w, h);
        up_open = true, up_lo = lo, up_hi = hi;
    }
    void upload_done() override {
        if (core == nullptr || !up_open) return;
        up_open = false;
        if (up_hi > up_lo) core->upload_bytes(gs, up_lo, gs.vram() + up_lo, up_hi - up_lo);
    }
    void store_image(uint32_t bp, uint32_t bw, uint32_t psm) override {
        if (core != nullptr) core->store(gs, bp, bw, psm);
    }
    void feed(const uint8_t* p, uint32_t qwc) {
        gs.gif(p, qwc);
        reads.clear();
        while (gs.image_read_pending()) {
            uint8_t d[16 * 64];
            const uint32_t n = gs.read_image(d, 64);
            if (n == 0) break;
            reads.insert(reads.end(), d, d + 16 * n);
        }
    }
};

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
    const auto [lo, hi] = B::transfer_bytes(bp, bw, psm, x, y, w, h);
    g_cur->core->upload(g_cur->gs, bp, bw, psm, x, y, w, h);
    g_cur->up_open = true, g_cur->up_lo = lo, g_cur->up_hi = hi;
}
void on_upload_done() {
    if (g_cur == nullptr || g_cur->core == nullptr || !g_cur->up_open) return;
    g_cur->up_open = false;
    if (g_cur->up_hi > g_cur->up_lo) g_cur->core->upload_bytes(g_cur->gs, g_cur->up_lo, g_cur->gs.vram() + g_cur->up_lo, g_cur->up_hi - g_cur->up_lo);
}
void on_store(uint32_t bp, uint32_t bw, uint32_t psm) {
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
    g_engine_dev.reset();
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
    auto rc = make_ref(error);
    if (!rc) std::fprintf(stderr, "g3: the reference: %s\n", error.c_str()), std::exit(2);
    auto ec = make_engine(error);
    if (!ec) std::fprintf(stderr, "g3: the engine's core: %s\n", error.c_str()), std::exit(2);
    EngineSide eng;
    ref.core = rc.get();
    eng.core = ec.get();
    g_ref_side = nullptr;
    wire(ref);
    long gifs = 0, reads = 0, vsyncs = 0, read_diff = 0, frame_diff = 0, path_odd = 0, first_frame = -1;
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
            g_cur = &ref;
            ref.gs.gif_kicked(data.data(), qwc, vu != 0, start);
            g_cur = nullptr;
            eng.gs.gif_kicked(data.data(), qwc, vu != 0, start);
            ++gifs, qwcs += qwc;
            break;
        }
        case 'R': {
            uint32_t qwc;
            get(&qwc, 4);
            ra.assign(qwc * 16ull, 0), rb.assign(qwc * 16ull, 0);
            g_cur = &ref;
            const uint32_t na = ref.gs.read_image(ra.data(), qwc);
            g_cur = nullptr;
            const uint32_t nb = eng.gs.read_image(rb.data(), qwc);
            ++reads;
            read_diff += na != nb || std::memcmp(ra.data(), rb.data(), 16ull * na) != 0;
            break;
        }
        case 'V': {
            uint64_t c7[7];
            get(c7, sizeof c7);
            rc->sync_all(ref.gs);
            ec->sync_all(eng.gs);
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
    rc.reset();
    ec.reset();
    g_engine_dev.reset();
    return frame_diff == 0 && read_diff == 0 && path_odd == 0 ? 0 : 1;
}

std::vector<char> load(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

}  // namespace

int main(int argc, char** argv) {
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
