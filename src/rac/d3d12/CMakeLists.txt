# The module d3d12_gpu_device (opt-in, Windows only): rac::gpu::Device on Direct3D 12, rac/d3d12/gpu_d3d12_device.{h,cpp}
# (docs/d3d12.md, section 6), on a device the game made itself. Next to vk_gpu_device, for a game that draws through the facade and
# not through rac::vk (rac2, Deadlocked). It has nothing of the layer under rac::vk (rac/vk/d3d12) and needs no target of the game.
if(NOT WIN32)
    message(FATAL_ERROR "rac-engine: d3d12_gpu_device is Windows' alone: name it in RAC_GAME_MODULES under if(WIN32).")
endif()
rac_engine_add_module(d3d12_gpu_device SOURCES gpu_d3d12_device.cpp PRIVATE_DEPS d3d12 dxgi dxguid)
include(${CMAKE_CURRENT_LIST_DIR}/GpuShaders.cmake)  # (rac_d3d12_gpu_shaders, for the game)
