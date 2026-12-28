#pragma once
// rac/crash/vulkan.h - the crash report's graphics card and driver from a Vulkan device. Included after the game's own Vulkan
// header (volk or vulkan.h); no other file of this module knows Vulkan.
#include "crash.h"

#include <string>

namespace rac::crash {

inline void set_vulkan_device(VkPhysicalDevice device) {
    if (device == VK_NULL_HANDLE) return;
    VkPhysicalDeviceDriverProperties d{};
    d.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
    VkPhysicalDeviceProperties2 p{};
    p.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    p.pNext = &d;
    vkGetPhysicalDeviceProperties2(device, &p);
    set(Field::kGpu, p.properties.deviceName);
    const auto v = p.properties.apiVersion;
    set(Field::kDriver, (std::string(d.driverName) + " " + d.driverInfo + ", Vulkan " + std::to_string(VK_API_VERSION_MAJOR(v)) + "." +
                         std::to_string(VK_API_VERSION_MINOR(v))).c_str());
}

}  // namespace rac::crash
