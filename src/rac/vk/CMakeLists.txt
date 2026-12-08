# src/rac/vk: Vulkan.
# Stage A1: the renderer's safety net, rac/vk/vk_safety.{h,cpp} (namespace rac::vk_safety; the start and device-lost markers in
# platform::config_dir(); env VK_MARKERS, VK_FAIL by RAC_ENV): no Vulkan call of its own.
# Stage A2: the device context, rac/vk/vk_context.{h,cpp} (namespace rac::vk), from rac3-native-game 1805d9d (what rac1's has beyond it:
# docs/compat.md). Env (RAC_ENV): VK_FAIL, VK_VALIDATION (1 the layer; testing: 2 its errors by where they come from, 3 and two hazards
# planted), VK_BEGIN_BARRIER, VK_PIPELINE_CACHE, VK_NO_PRESENT_WAIT, PERF_WORLD_DYN, PERF_VK_STATE_CACHE, PERF_COPY_BARRIERS, PERF_READ_STAGE,
# IMAGE_STATS, RT (knob 1). The shaders are the game's: a game built without them calls init_no_shaders instead of init.
#   RAC_KNOB_VK_RAY_TRACING   0 the device's ray queries never turned on (rac3), 1 turned on when the device has them unless
#                             <PREFIX>RT=0 (rac1's ray-traced water reflections)
#   RAC_GAME_RENDERER_ROW     where the game's options choose the renderer ("Options > Graphics > Renderer"): the log's line
#                             when the GPU is lost
# The game must have made the targets volk (with the Vulkan headers), glfw and imgui (with its Vulkan backend on its include path)
# before.
if(NOT DEFINED RAC_KNOB_VK_RAY_TRACING OR NOT "${RAC_KNOB_VK_RAY_TRACING}" MATCHES "^[01]$")
    message(FATAL_ERROR "rac-engine: vk needs RAC_KNOB_VK_RAY_TRACING (0 or 1, the game's current behaviour: src/rac/vk/CMakeLists.txt).")
endif()
if("${RAC_GAME_RENDERER_ROW}" STREQUAL "" OR "${RAC_GAME_RENDERER_ROW}" MATCHES "[%\"\\]")  # (it goes into a printf format)
    message(FATAL_ERROR "rac-engine: vk needs RAC_GAME_RENDERER_ROW (where the game's options choose the renderer, plain words: src/rac/vk/CMakeLists.txt).")
endif()
foreach(_t volk glfw imgui)
    if(NOT TARGET ${_t})
        message(FATAL_ERROR "rac-engine: vk needs the game's target ${_t} (made before add_subdirectory(engine)).")
    endif()
endforeach()
rac_engine_add_module(vk SOURCES vk_safety.cpp vk_context.cpp PRIVATE_DEPS rac::core rac::profiler glfw imgui DEPS rac::platform volk)
