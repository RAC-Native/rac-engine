#pragma once
// Include after volk or the Vulkan prototypes.
#include "memory.h"
#include <cstring>
#include <vector>

namespace rac::packs {
inline void use_vk_memory(VkPhysicalDevice device) {
    uint32_t count = 0;
    if (vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr) != VK_SUCCESS) return;
    std::vector<VkExtensionProperties> exts(count);
    if (vkEnumerateDeviceExtensionProperties(device, nullptr, &count, exts.data()) != VK_SUCCESS) return;
    for (const auto& e : exts) {
        if (std::strcmp(e.extensionName, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME)) continue;
        set_query(device, [](void* handle) {
            auto physical = static_cast<VkPhysicalDevice>(handle);
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(physical, &props);
            VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{};
            budget.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
            VkPhysicalDeviceMemoryProperties2 heaps{};
            heaps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
            heaps.pNext = &budget;
            vkGetPhysicalDeviceMemoryProperties2(physical, &heaps);
            Memory result;
            result.shared = props.deviceType != VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
            // Do not pool unrelated heaps. An array has to fit in one.
            for (uint32_t i = 0; i < heaps.memoryProperties.memoryHeapCount; ++i) {
                const auto& heap = heaps.memoryProperties.memoryHeaps[i];
                if (!(heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) || heap.size <= result.total) continue;
                result.total = heap.size;
                result.free = budget.heapBudget[i] > budget.heapUsage[i] ? budget.heapBudget[i] - budget.heapUsage[i] : 0;
            }
            return result;
        });
        return;
    }
}
} // namespace rac::packs
