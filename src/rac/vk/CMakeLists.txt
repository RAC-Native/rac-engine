# src/rac/vk: Vulkan.
# Stage A1: the renderer's safety net, rac/vk/vk_safety.{h,cpp}: the module vk_safety (safety/CMakeLists.txt), which rac::vk links.
# Stage A2: the device context, rac/vk/vk_context.{h,cpp} (namespace rac::vk), from rac3-native-game 1805d9d (what rac1's has beyond it:
# docs/compat.md). Env (RAC_ENV): VK_FAIL, VK_VALIDATION (1 the layer; testing: 2 its errors by where they come from, 3 and two hazards
# planted), VK_DEPTH_DRAW (testing: 1 a depth is never blitted, always drawn), VK_BEGIN_BARRIER, VK_PIPELINE_CACHE, VK_NO_PRESENT_WAIT, PERF_WORLD_DYN, PERF_VK_STATE_CACHE, PERF_COPY_BARRIERS, PERF_READ_STAGE,
# IMAGE_STATS, RT (knob 1). The shaders are the game's: a game built without them calls init_no_shaders instead of init.
#   RAC_KNOB_VK_RAY_TRACING   0 the device's ray queries never turned on (rac3), 1 turned on when the device has them unless
#                             <PREFIX>RT=0 (rac1's ray-traced water reflections)
#   RAC_GAME_RENDERER_ROW     where the game's options choose the renderer ("Options > Graphics > Renderer"): the log's line
#                             when the GPU is lost
# and two with rac3's value when unset:
#   RAC_KNOB_VK_GPU_CHOICE    0 the Automatic choice only (rac3); 1 rac1's GPU row: list_gpus, set_gpu_choice, device_name, <PREFIX>GPU
#                             and the log's [gpu] lines (vk_context.h); 2 as 1, and also a kind: <PREFIX>GPU=integrated or =discrete,
#                             set_gpu_choice("integrated" or "discrete", "") (the first device of that kind; the default stays Automatic)
#   RAC_KNOB_VK_PERF          1 rac3's M34 .. M58 (its docs/performance.md) as rac3 has them: the device's extra features turned on
#                             where it has them (vertexPipelineStoresAndAtomics, drawIndirectCount, dynamic rendering local read,
#                             image compression control, and color write enable unless PERF_WORLD_DYN=0), and the switches
#                             VK_BEGIN_BARRIER, PERF_VK_STATE_CACHE, PERF_COPY_BARRIERS, PERF_READ_STAGE on unless =0;
#                             0 the device and the frames as rac1's: none of those features turned on (nor named in the log),
#                             each switch off unless =1. M58's barrier is a fix of a real hazard: a game with 0 can measure it with
#                             VK_BEGIN_BARRIER=1 and then take it.
# The profiler's zone around the swapchain image's wait is the game's option RAC_PROF_ACQUIRE (rac/profiler/zones.def).
# The game must have made the targets volk (with the Vulkan headers), glfw and imgui (with its Vulkan backend on its include path)
# before; glfw not with RAC_KNOB_VK_GLFW 0, imgui not with RAC_KNOB_VK_IMGUI 0. Both optional, unset 1:
#   RAC_KNOB_VK_GLFW    1 the window's extensions, surface, size and Wayland check through GLFW; 0 through the game's
#                       rac::vk::WindowSystem (set_window_system, init_window: SDL3's for rac2 / Deadlocked)
#   RAC_KNOB_VK_IMGUI   1 render_imgui with Dear ImGui's Vulkan backend; 0 none (render_imgui not defined)
if(NOT DEFINED RAC_KNOB_VK_RAY_TRACING OR NOT "${RAC_KNOB_VK_RAY_TRACING}" MATCHES "^[01]$")
    message(FATAL_ERROR "rac-engine: vk needs RAC_KNOB_VK_RAY_TRACING (0 or 1, the game's current behaviour: src/rac/vk/CMakeLists.txt).")
endif()
if("${RAC_GAME_RENDERER_ROW}" STREQUAL "" OR "${RAC_GAME_RENDERER_ROW}" MATCHES "[%\"\\]")  # (it goes into a printf format)
    message(FATAL_ERROR "rac-engine: vk needs RAC_GAME_RENDERER_ROW (where the game's options choose the renderer, plain words: src/rac/vk/CMakeLists.txt).")
endif()
if(DEFINED RAC_KNOB_VK_GPU_CHOICE AND NOT "${RAC_KNOB_VK_GPU_CHOICE}" MATCHES "^[012]$")
    message(FATAL_ERROR "rac-engine: RAC_KNOB_VK_GPU_CHOICE is '${RAC_KNOB_VK_GPU_CHOICE}' (0, 1 or 2: src/rac/vk/CMakeLists.txt).")
endif()
#   RAC_KNOB_VK_ROBUST_BUFFER_ACCESS   1 enables bounds checks on shader buffer accesses (default 0).
foreach(knob RAC_KNOB_VK_PERF RAC_KNOB_VK_GLFW RAC_KNOB_VK_IMGUI RAC_KNOB_VK_ROBUST_BUFFER_ACCESS)
    if(DEFINED ${knob} AND NOT "${${knob}}" MATCHES "^[01]$")
        message(FATAL_ERROR "rac-engine: ${knob} is '${${knob}}' (0 or 1: src/rac/vk/CMakeLists.txt).")
    endif()
endforeach()
set(_rac_vk_deps volk)
set(_rac_vk_private "")
if(NOT DEFINED RAC_KNOB_VK_GLFW OR RAC_KNOB_VK_GLFW EQUAL 1)
    list(APPEND _rac_vk_private glfw)
endif()
if(NOT DEFINED RAC_KNOB_VK_IMGUI OR RAC_KNOB_VK_IMGUI EQUAL 1)
    list(APPEND _rac_vk_private imgui)
endif()
foreach(_t ${_rac_vk_deps} ${_rac_vk_private})
    if(NOT TARGET ${_t})
        message(FATAL_ERROR "rac-engine: vk needs the game's target ${_t} (made before add_subdirectory(engine)).")
    endif()
endforeach()
# RAC_GAME_VK_APPLE_SOURCES (optional): on macOS, the game's own implementation of rac/vk/vk_context.h, compiled in this module in
# place of vk_context.cpp (rac1: its Metal renderer, runtime/mtl/vk_on_metal.mm, with its MSL shaders; the game adds what those
# files need to rac_vk after add_subdirectory(engine): include directories, Metal's frameworks). Unset: vk_context.cpp there too.
set(_rac_vk_sources vk_context.cpp)
if(APPLE AND RAC_GAME_VK_APPLE_SOURCES)
    set(_rac_vk_sources ${RAC_GAME_VK_APPLE_SOURCES})
endif()
# RAC_KNOB_VK_GPU_DEVICE (optional, unset: 0): 1 adds rac/vk/gpu_vk_device.{h,cpp}, rac::gpu::Device (rac/facade/gpu_device.h)
# on Vulkan (docs/gpu-device.md; its self-test: tests/gpu_vk/run.sh). No game uses it yet.
if(DEFINED RAC_KNOB_VK_GPU_DEVICE AND NOT "${RAC_KNOB_VK_GPU_DEVICE}" MATCHES "^[01]$")
    message(FATAL_ERROR "rac-engine: RAC_KNOB_VK_GPU_DEVICE is '${RAC_KNOB_VK_GPU_DEVICE}' (0 or 1: src/rac/vk/CMakeLists.txt).")
endif()
if(RAC_KNOB_VK_GPU_DEVICE)
    list(APPEND _rac_vk_sources gpu_vk_device.cpp)
endif()
# RAC_KNOB_VK_D3D12 (optional, unset: 0): 1 adds Direct3D 12 beside Vulkan on Windows (d3d12/, docs/d3d12.md): rac::vk's functions
# become vk_dispatch.cpp's, which forwards them to the backend select_backend (vk_backend.h) picked before init, Vulkan unless told
# otherwise. The game gives its shaders to rac::d3d12::set_shaders (made by tools/d3d12/gen_shaders.py), and its imgui target also has
# Dear ImGui's DX12 backend. On every other system, and unset, this module is Vulkan alone, its object the same as before the knob.
if(DEFINED RAC_KNOB_VK_D3D12 AND NOT "${RAC_KNOB_VK_D3D12}" MATCHES "^[01]$")
    message(FATAL_ERROR "rac-engine: RAC_KNOB_VK_D3D12 is '${RAC_KNOB_VK_D3D12}' (0 or 1: src/rac/vk/CMakeLists.txt).")
endif()
if(WIN32 AND RAC_KNOB_VK_D3D12)
    list(APPEND _rac_vk_sources vk_dispatch.cpp d3d12/d3d12_context.cpp d3d12/d3d12_commands.cpp d3d12/d3d12_rt.cpp d3d12/d3d12_check.cpp)
    set_source_files_properties(vk_context.cpp PROPERTIES COMPILE_DEFINITIONS RAC_VK_BACKEND_NS=native)
    list(APPEND _rac_vk_private d3d12 dxgi dxguid)
    include(${CMAKE_CURRENT_LIST_DIR}/d3d12/D3d12Shaders.cmake)  # (rac_vk_d3d12_shaders, for the game)
else()
    list(APPEND _rac_vk_sources vk_backend.cpp)
endif()
rac_engine_add_module(vk SOURCES ${_rac_vk_sources} PRIVATE_DEPS rac::core rac::profiler ${_rac_vk_private} DEPS rac::vk_safety rac::platform volk)
