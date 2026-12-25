# tests/d3d12: the Vulkan commands the games record, drawn by both of rac::vk's backends (docs/d3d12.md), with no game: Windows, or
# MinGW and Wine with vkd3d-proton (run.sh). On another system only Vulkan's half is built.
#   cmake -S tests/d3d12 -B <build dir> [-DDXC_DIR=<where dxc.exe is>] [-DDEPS_DIR=<a build's _deps, already downloaded>]
cmake_minimum_required(VERSION 3.20)
project(rac-engine-d3d12-test LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
set(DXC_DIR "" CACHE PATH "the folder of Microsoft's dxc (1.9.2609 or later)")
set(DEPS_DIR "" CACHE PATH "a game build's _deps, instead of a download")
if(NOT DEPS_DIR)
    include(FetchContent)
    FetchContent_Declare(vulkan_headers
        URL      https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/v1.3.296.tar.gz
        URL_HASH SHA256=e204e0b3c19f622d197df945737f5db913d6621830999b8578d34e80a7c90585
        SOURCE_SUBDIR _no_cmake)
    FetchContent_Declare(volk
        URL      https://github.com/zeux/volk/archive/refs/tags/vulkan-sdk-1.3.296.0.tar.gz
        URL_HASH SHA256=8ffd0e81e29688f4abaa39e598937160b098228f37503903b10d481d4862ab85
        SOURCE_SUBDIR _no_cmake)
    FetchContent_MakeAvailable(vulkan_headers volk)
    set(DEPS_DIR ${CMAKE_BINARY_DIR}/_deps)
endif()
add_library(volk STATIC ${DEPS_DIR}/volk-src/volk.c)
target_include_directories(volk SYSTEM PUBLIC ${DEPS_DIR}/volk-src ${DEPS_DIR}/vulkan_headers-src/include)
target_compile_definitions(volk PUBLIC VK_NO_PROTOTYPES)
if(NOT WIN32)
    target_link_libraries(volk PUBLIC ${CMAKE_DL_LIBS})
endif()

# (a description of its own: no window, no OpenGL, no Dear ImGui; the profiler's stages are rac1's)
set(RAC_GAME_ID 3)
set(RAC_GAME_NAME test)
set(RAC_GAME_APP_NAME rac-d3d12-test)
set(RAC_GAME_ENV_PREFIX RAC3_)
set(RAC_GAME_NAMESPACE test)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_RENDERER_ROW "Options > Graphics > Renderer")
set(RAC_GAME_PROFILER_ZONES ${CMAKE_CURRENT_SOURCE_DIR}/../build/rac1/rac_game/profiler_zones.def)
set(RAC_GAME_MODULES vk)
set(RAC_KNOB_COROUTINE 0)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
set(RAC_KNOB_JOBS_ONE_CALLER 0)
set(RAC_KNOB_PROFILER_GL 0)
set(RAC_KNOB_VK_RAY_TRACING 0)
set(RAC_KNOB_VK_GLFW 0)
set(RAC_KNOB_VK_IMGUI 0)
set(RAC_KNOB_VK_D3D12 1)
set(RAC_KNOB_VK_GPU_CHOICE 1)  # (RAC3_GPU=<a part of the name>: the GPU that draws, for both renderers)
add_subdirectory(../.. engine)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_program(TEST_GLSLC glslc REQUIRED)
set(gen ${CMAKE_BINARY_DIR}/generated)
add_custom_command(OUTPUT ${gen}/test_shaders.h
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/shaders.py --spirv ${gen} ${TEST_GLSLC}
    DEPENDS shaders.py VERBATIM)
add_executable(d3d12_test test.cpp ${gen}/test_shaders.h)
target_include_directories(d3d12_test PRIVATE ${gen})
target_compile_options(d3d12_test PRIVATE -Wall -Wextra)
target_link_libraries(d3d12_test PRIVATE rac::vk)
if(WIN32)
    rac_vk_d3d12_shaders(d3d12_test SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/shaders.py DEPENDS ${gen}/test_shaders.h DXC_HINTS ${DXC_DIR} REQUIRED)
    target_link_options(d3d12_test PRIVATE -static)
endif()
