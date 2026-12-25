# tests/vk: a submit the driver refuses (rac/vk/vk_context.cpp's submit_work), with the drivers and the volk of the caller:
#   cmake -S tests/vk -B <build dir> -DVOLK=<volk's source> -DVK_HEADERS=<Vulkan-Headers>/include && cmake --build <build dir> &&
#   ctest --test-dir <build dir>
# Any Vulkan 1.3 device does (a software one too: lavapipe). A window's part is on VK_EXT_headless_surface, skipped without it. No game, no
# shader; with VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation the layer's errors are in the test's log.
cmake_minimum_required(VERSION 3.24)
project(rac-engine-vk-test LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(volk STATIC ${VOLK}/volk.c)
target_include_directories(volk PUBLIC ${VOLK} ${VK_HEADERS})
target_compile_definitions(volk PUBLIC VK_NO_PROTOTYPES)
target_link_libraries(volk PUBLIC ${CMAKE_DL_LIBS})

set(RAC_GAME_ID 1)
set(RAC_GAME_NAME vktest)
set(RAC_GAME_APP_NAME vktest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE vktest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_RENDERER_ROW "Options > Renderer")
set(RAC_GAME_PROFILER_ZONES ${CMAKE_CURRENT_SOURCE_DIR}/../build/rac1/rac_game/profiler_zones.def)
set(RAC_KNOB_PROFILER_GL 0)
set(RAC_KNOB_COROUTINE 1)
set(RAC_KNOB_WIN32_THREAD_LIST 1)
set(RAC_KNOB_VK_RAY_TRACING 0)
set(RAC_KNOB_VK_GLFW 0)
set(RAC_KNOB_VK_IMGUI 0)
set(RAC_GAME_MODULES core platform profiler vk_safety vk)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(refused_test refused_test.cpp)
target_link_libraries(refused_test PRIVATE rac::vk)
foreach(where IN ITEMS none frame part flush upload upload_waited read timed)
    foreach(how IN ITEMS once always)
        foreach(window IN ITEMS headless window)
            set(name refused_${where}_${how}_${window})
            add_test(NAME ${name} COMMAND refused_test ${where} ${how} ${window})
            set_tests_properties(${name} PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77 ENVIRONMENT RAC9_VK_PIPELINE_CACHE=0)
        endforeach()
    endforeach()
endforeach()
