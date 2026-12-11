// tests/gpu_vk/selftest.cpp: rac::vk's rac::gpu::Device (rac/vk/gpu_vk_device.h) on a headless Vulkan 1.3 device, after
// its checks (checks.h).
// selftest <dir of test.{comp,vert,frag}.spv> [<GPU index>]; run.sh builds and runs it on every GPU.
#include <rac/vk/gpu_vk_device.h>

#include "dl_checks.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <vector>

using namespace rac::gpu;

namespace {
using namespace gpu_test;

struct Headless {
    rac::vk::GpuContext c;
    std::mutex m;
    std::string name;
    bool init(int want, std::string& error) {
        if (volkInitialize() != VK_SUCCESS) return error = "no Vulkan loader", false;
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "rac-engine gpu selftest", 0, nullptr, 0, VK_API_VERSION_1_3};
        VkInstanceCreateInfo ici{};
        ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        ici.pApplicationInfo = &app;
        if (vkCreateInstance(&ici, nullptr, &c.instance) != VK_SUCCESS) return error = "vkCreateInstance failed", false;
        volkLoadInstance(c.instance);
        std::uint32_t n = 0;
        vkEnumeratePhysicalDevices(c.instance, &n, nullptr);
        std::vector<VkPhysicalDevice> pds(n);
        vkEnumeratePhysicalDevices(c.instance, &n, pds.data());
        if (want < 0 || want >= static_cast<int>(n)) return error = "no GPU " + std::to_string(want) + " (" + std::to_string(n) + ")", false;
        c.physical = pds[static_cast<std::size_t>(want)];
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(c.physical, &props);
        name = props.deviceName;
        if (props.apiVersion < VK_API_VERSION_1_3) return error = name + ": not Vulkan 1.3", false;
        std::uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(c.physical, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qf(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(c.physical, &qn, qf.data());
        for (c.queue_family = 0; c.queue_family < qn && !(qf[c.queue_family].queueFlags & VK_QUEUE_GRAPHICS_BIT); ++c.queue_family) {}
        std::uint32_t en = 0;
        vkEnumerateDeviceExtensionProperties(c.physical, nullptr, &en, nullptr);
        std::vector<VkExtensionProperties> ex(en);
        vkEnumerateDeviceExtensionProperties(c.physical, nullptr, &en, ex.data());
        auto has = [&](const char* e) {
            for (auto& x : ex)
                if (std::strcmp(x.extensionName, e) == 0) return true;
            return false;
        };
        std::vector<const char*> dexts;
        VkPhysicalDeviceVulkan13Features f13{};
        f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        f13.dynamicRendering = f13.synchronization2 = VK_TRUE;
        VkPhysicalDeviceDynamicRenderingLocalReadFeaturesKHR lr{};
        lr.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_LOCAL_READ_FEATURES_KHR;
        VkPhysicalDeviceProvokingVertexFeaturesEXT pv{};
        pv.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT;
        void** tail = &f13.pNext;
        if (has(VK_KHR_DYNAMIC_RENDERING_LOCAL_READ_EXTENSION_NAME)) {
            VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &lr, {}};
            vkGetPhysicalDeviceFeatures2(c.physical, &f2);
            if (lr.dynamicRenderingLocalRead) dexts.push_back(VK_KHR_DYNAMIC_RENDERING_LOCAL_READ_EXTENSION_NAME), *tail = &lr, tail = &lr.pNext, c.local_read = true;
        }
        if (has(VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME)) {
            VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &pv, {}};
            vkGetPhysicalDeviceFeatures2(c.physical, &f2);
            pv.transformFeedbackPreservesProvokingVertex = VK_FALSE;
            if (pv.provokingVertexLast) dexts.push_back(VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME), *tail = &pv, tail = &pv.pNext, c.provoking_vertex = true;
        }
        const float pri = 1.0f;
        VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, c.queue_family, 1, &pri};
        VkDeviceCreateInfo dci{};
        dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        dci.pNext = &f13;
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
        dci.enabledExtensionCount = static_cast<std::uint32_t>(dexts.size());
        dci.ppEnabledExtensionNames = dexts.data();
        if (vkCreateDevice(c.physical, &dci, nullptr, &c.device) != VK_SUCCESS) return error = name + ": vkCreateDevice failed", false;
        volkLoadDevice(c.device);
        vkGetDeviceQueue(c.device, c.queue_family, 0, &c.queue);
        c.queue_mutex = &m;
        return true;
    }
    ~Headless() {
        if (c.device) vkDestroyDevice(c.device, nullptr);
        if (c.instance) vkDestroyInstance(c.instance, nullptr);
    }
};

}  // namespace

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : ".";
    Headless vk;
    std::string error;
    if (!vk.init(argc > 2 ? std::atoi(argv[2]) : 0, error)) {
        std::printf("[gpu-selftest] no Vulkan device: %s\n", error.c_str());
        return 2;
    }
    std::printf("[gpu-selftest] on %s (local read %d, provoking vertex %d)\n", vk.name.c_str(), vk.c.local_read, vk.c.provoking_vertex);
    const std::vector<char> comp = load(dir + "/test.comp.spv"), vert = load(dir + "/test.vert.spv"), frag = load(dir + "/test.frag.spv"),
                            attr = load(dir + "/test_attr.vert.spv"), ind = load(dir + "/test_indirect.comp.spv"),
                            dst = load(dir + "/test_dst.frag.spv"), dcopy = load(dir + "/test_dst_copy.frag.spv");
    const ShaderBlob blobs[] = {{10, ShaderStage::Compute, comp.data(), comp.size(), "main"},
                                {20, ShaderStage::Vertex, vert.data(), vert.size(), "main"},
                                {21, ShaderStage::Vertex, attr.data(), attr.size(), "main"},
                                {30, ShaderStage::Fragment, frag.data(), frag.size(), "main"},
                                {11, ShaderStage::Compute, ind.data(), ind.size(), "main"},
                                {31, ShaderStage::Fragment, dst.data(), dst.size(), "main"},
                                {32, ShaderStage::Fragment, dcopy.data(), dcopy.size(), "main"}};
    const VertexLayout layouts[] = {gpu_test::attr_layout(), gpu_test::inst_layout()};
    int failed = 0;
    for (int run = 0; run < 2; ++run) {  // (the second with the first's pipeline cache)
        ShaderTable t{blobs, 7, layouts, 2};
        const std::vector<std::uint8_t> cache = gpu_test::g_cache;
        if (run == 1) {
            std::printf("[gpu-selftest] again, with the pipeline cache's %zu bytes\n", cache.size());
            t.pipeline_cache = cache.data(), t.pipeline_cache_size = cache.size();
        }
        auto dev = rac::vk::create_gpu_device(vk.c);
        if (!dev || !dev->init(t, 2, error)) {
            std::printf("[gpu-selftest] the device: %s\n", error.c_str());
            return 1;
        }
        failed += gpu_test::run_checks(*dev);
        failed += gpu_test::run_dl_checks(*dev);  // (Deadlocked's renderer on the facade: dl_checks.h)
    }
    gpu_test::g_failed = failed;
    std::printf("[gpu-selftest] %s: %s\n", vk.name.c_str(), gpu_test::g_failed == 0 ? "passed" : "FAILED");
    return gpu_test::g_failed == 0 ? 0 : 1;
}
