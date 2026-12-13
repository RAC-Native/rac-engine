# The module vk_gpu_device (opt-in): rac::gpu::Device on Vulkan, rac/vk/gpu_vk_device.{h,cpp} (docs/gpu-device.md, section 6) on a
# device the game made itself (rac2's, Deadlocked's VkContext: GpuContext's fields), without rac::vk's device context, so without
# vk_context.cpp, GLFW or ImGui. It has create_gpu_device only (gpu_context_from_rac_vk needs rac::vk: there use
# RAC_KNOB_VK_GPU_DEVICE 1 in rac::vk instead; the two together would define create_gpu_device twice).
# How the Vulkan functions are reached (optional, unset: 0):
#   RAC_KNOB_VK_GPU_DEVICE_LOADER   0 through volk (the game's target volk, VK_NO_PROTOTYPES), as rac::vk;
#                                   1 through the loader's own prototypes (the game's target RAC_GAME_VK_LOADER_TARGET, unset
#                                   Vulkan::Vulkan; no volk, whose vk* globals would clash with the loader's exports: rac2)
if(DEFINED RAC_KNOB_VK_GPU_DEVICE_LOADER AND NOT "${RAC_KNOB_VK_GPU_DEVICE_LOADER}" MATCHES "^[01]$")
    message(FATAL_ERROR "rac-engine: RAC_KNOB_VK_GPU_DEVICE_LOADER is '${RAC_KNOB_VK_GPU_DEVICE_LOADER}' (0 or 1: src/rac/vk/gpu_device/CMakeLists.txt).")
endif()
if(RAC_KNOB_VK_GPU_DEVICE AND vk IN_LIST RAC_ENGINE_CHOSEN)
    message(FATAL_ERROR "rac-engine: vk_gpu_device and RAC_KNOB_VK_GPU_DEVICE 1 both build gpu_vk_device.cpp: choose one (src/rac/vk/gpu_device/CMakeLists.txt).")
endif()
if(RAC_KNOB_VK_GPU_DEVICE_LOADER)
    if("${RAC_GAME_VK_LOADER_TARGET}" STREQUAL "")
        set(RAC_GAME_VK_LOADER_TARGET Vulkan::Vulkan)
    endif()
    set(_rac_vkgd_vulkan ${RAC_GAME_VK_LOADER_TARGET})
else()
    set(_rac_vkgd_vulkan volk)
endif()
if(NOT TARGET ${_rac_vkgd_vulkan})
    message(FATAL_ERROR "rac-engine: vk_gpu_device needs the game's target ${_rac_vkgd_vulkan} (made before add_subdirectory(engine)).")
endif()
rac_engine_add_module(vk_gpu_device SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../gpu_vk_device.cpp DEPS ${_rac_vkgd_vulkan})  # (rac/facade/gpu_device.h: on engine/src, no target)
target_compile_definitions(rac_vk_gpu_device PRIVATE RAC_GPU_VK_STANDALONE)
if(RAC_KNOB_VK_GPU_DEVICE_LOADER)
    # (PUBLIC: gpu_vk_device.h includes <vulkan/vulkan.h> in place of <volk.h> for the game's files too)
    target_compile_definitions(rac_vk_gpu_device PUBLIC RAC_VK_LOADER_PROTOTYPES=1)
endif()
