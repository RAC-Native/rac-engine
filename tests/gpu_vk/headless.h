// tests/gpu_vk/headless.h: a headless Vulkan 1.3 device for the tests of what runs on rac::gpu::Device (RAC_TEST_D3D12: a Direct3D 12
// one, tests/gpu_d3d12/headless.h).
#pragma once

#ifdef RAC_TEST_D3D12
#include "../gpu_d3d12/headless.h"
#else

#include <rac/vk/gpu_vk_device.h>

#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace gpu_test {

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
        VkPhysicalDeviceFeatures can{}, on{};
        vkGetPhysicalDeviceFeatures(c.physical, &can);
        on.samplerAnisotropy = can.samplerAnisotropy;
        on.dualSrcBlend = can.dualSrcBlend;  // (the GS core)
        on.shaderClipDistance = can.shaderClipDistance;  // (a view with a cut: rac/scene)
        c.anisotropy = can.samplerAnisotropy == VK_TRUE;
        const float pri = 1.0f;
        VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, c.queue_family, 1, &pri};
        VkDeviceCreateInfo dci{};
        dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        dci.pNext = &f13;
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
        dci.enabledExtensionCount = static_cast<std::uint32_t>(dexts.size());
        dci.ppEnabledExtensionNames = dexts.data();
        dci.pEnabledFeatures = &on;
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

inline auto make_device(Headless& h) { return rac::vk::create_gpu_device(h.c); }

}  // namespace gpu_test
#endif
