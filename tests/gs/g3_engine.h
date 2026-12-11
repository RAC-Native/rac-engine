// tests/gs/g3_engine.h: the engine's side of G2b and G3 (docs/gs.md sections 10 and 11) -- a Vulkan device of its own, the
// facade on it, the engine's replica (rac::gs) and core (rac::gs_gpu) -- shared by g2b_core.cpp (the scenes, --replay) and
// g3_live.cpp (inside a scratch rac2-boot, fed as the capture's records are).
#pragma once

#include <functional>

#include <rac/facade/gpu_device.h>
#include <rac/vk/gpu_vk_device.h>

#include <rac/gs/gs_replica.h>
#include <rac/gs_gpu/gs_core.h>
#include <rac/gs_gpu/gs_facade_device.h>

#include <cstdint>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace g3e {
using std::uint32_t;
using std::uint8_t;
using std::uint64_t;

// ---- one device for both ----
struct Device {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t family = 0;
    bool local_read = false;
    std::mutex m;
    std::mutex* qm = &m;  // (the queue's lock: another's when the device is another's)
    bool owned = true;    // (false: another made the device, adopt() gave it)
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
    // Another's device (a game's window renderer's), used as it is
    void adopt(VkInstance i, VkPhysicalDevice p, VkDevice d, uint32_t fam, VkQueue q, std::mutex* lock, bool lr) {
        instance = i, physical = p, device = d, family = fam, queue = q, qm = lock, local_read = lr, owned = false;
        VkPhysicalDeviceProperties pp;
        vkGetPhysicalDeviceProperties(p, &pp);
        name = pp.deviceName;
    }
    // (called by main before it returns: at static exit the validation layer's own state may be gone, and it aborts)
    void destroy() {
        if (owned) {
            if (device) vkDestroyDevice(device, nullptr);
            if (instance) vkDestroyInstance(instance, nullptr);
        }
        device = VK_NULL_HANDLE, instance = VK_NULL_HANDLE;
    }
    ~Device() { destroy(); }
};
inline Device g_dev;
// (g2b --replay with G2B_SPLIT=1: the time each side's core takes -- its draws, uploads, stores -- inside its replica's work: [0]
// rac2's, [1] the engine's)
inline bool g_split = std::getenv("G2B_SPLIT") != nullptr;
inline double g_core_ms[2] = {0, 0};
inline double g_cat_ms[2][4] = {};  // (by kind: 0 draws, 1 uploads, 2 stores, 3 the vsyncs' sync_all)
struct CoreTime {
    int side, cat;
    std::chrono::steady_clock::time_point t0;
    explicit CoreTime(int s, int c = 0) : side(s), cat(c), t0(g_split ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{}) {}
    ~CoreTime() {
        if (!g_split) return;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        g_core_ms[side] += ms, g_cat_ms[side][cat] += ms;
    }
};
inline std::vector<std::vector<char>> g_spv;  // (the facade's shaders' SPIR-V)

inline std::unique_ptr<rac::gpu::Device> facade_device(std::string& error) {
    rac::vk::GpuContext c;
    c.instance = g_dev.instance, c.physical = g_dev.physical, c.device = g_dev.device, c.queue_family = g_dev.family, c.queue = g_dev.queue;
    c.queue_mutex = g_dev.qm;
    c.local_read = g_dev.local_read;
    auto d = rac::vk::create_gpu_device(c);
    if (!d) error = "no facade device";
    return d;
}
inline std::vector<rac::gpu::ShaderBlob> facade_shaders() {
    using rac::gpu::ShaderStage;
    namespace F = rac::gs_gpu::facade;
    std::vector<rac::gpu::ShaderBlob> v = {
        {F::kVert, ShaderStage::Vertex, g_spv[0].data(), g_spv[0].size(), "main", {1, 1, 1}},
        {F::kFrag, ShaderStage::Fragment, g_spv[1].data(), g_spv[1].size(), "main", {1, 1, 1}},
        {F::kEarly, ShaderStage::Fragment, g_spv[2].data(), g_spv[2].size(), "main", {1, 1, 1}},
        {F::kFetch, ShaderStage::Fragment, g_spv[3].data(), g_spv[3].size(), "main", {1, 1, 1}},
        {F::kDst, ShaderStage::Fragment, g_spv[4].data(), g_spv[4].size(), "main", {1, 1, 1}},
    };
    // (G4.4, optional, those given: the MRP frame's vertex shaders and the ties')
    const rac::gpu::ShaderId more[] = {F::kMrpGs, F::kMrpGsz, F::kTie, F::kMrpTie, F::kMrpTieInst, F::kTfragComp, F::kSimple, F::kSimpleEarly,
                                       F::kMrpAo,  F::kMrpMxaoPyr, F::kMrpMxao, F::kMrpAoBlur};
    for (std::size_t i = 0; i < std::size(more) && 5 + i < g_spv.size(); ++i) {
        if (g_spv[5 + i].empty()) continue;
        const bool cs = more[i] == F::kTfragComp, fs = more[i] == F::kSimple || more[i] == F::kSimpleEarly || more[i] == F::kMrpMxaoPyr ||
                       more[i] == F::kMrpMxao || more[i] == F::kMrpAoBlur;
        v.push_back({more[i], cs ? ShaderStage::Compute : fs ? ShaderStage::Fragment : ShaderStage::Vertex, g_spv[5 + i].data(), g_spv[5 + i].size(),
                     "main", {static_cast<std::uint16_t>(cs ? 64 : 1), 1, 1}});
    }
    return v;
}
// (the facade's device owned by the GS device: make_device's owning form, a game's switch)
inline std::unique_ptr<rac::gs_gpu::GsRenderer> make_engine(
    std::string& error, std::unique_ptr<rac::gs_gpu::GsDevice> (*wrap)(std::unique_ptr<rac::gs_gpu::GsDevice>) = nullptr) {
    auto d = rac::gs_gpu::facade::make_device(facade_device(error), facade_shaders());
    if (!d) return nullptr;
    return rac::gs_gpu::create_gs_core(wrap != nullptr ? wrap(std::move(d)) : std::move(d), error);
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
            if (on_prim) on_prim(p);
            CoreTime ct(1);
            if (core != nullptr) core->draw(gs, p);
        });
    }
    // (G3 live) the game's marks at each kick (Hooks::kick), and each primitive handed on (before the core)
    std::function<bool(A::Gs&, A::Primitive&)> on_kick;
    std::function<void(const A::Primitive&)> on_prim;
    bool kick(A::Gs& g, A::Primitive& p) override { return on_kick ? on_kick(g, p) : true; }
    void upload(uint32_t bp, uint32_t bw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h) override {
        if (core == nullptr) return;
        CoreTime ct(1, 1);
        const auto [lo, hi] = A::transfer_bytes(bp, bw, psm, x, y, w, h);
        core->upload(gs, bp, bw, psm, x, y, w, h);
        up_open = true, up_lo = lo, up_hi = hi;
    }
    void upload_done() override {
        if (core == nullptr || !up_open) return;
        up_open = false;
        CoreTime ct(1, 1);
        if (up_hi > up_lo) core->upload_bytes(gs, up_lo, gs.vram() + up_lo, up_hi - up_lo);
    }
    void store_image(uint32_t bp, uint32_t bw, uint32_t psm) override {
        CoreTime ct(1, 2);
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

}  // namespace g3e
