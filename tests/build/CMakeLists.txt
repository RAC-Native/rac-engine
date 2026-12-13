# tests/build: the engine's modules compiled with a game's description, outside the game (no game data, nothing run):
#   cmake -S tests/build -B <build dir> -DGAME=rac1|rac3 -DGAME_DIR=<the game's sources> -DDEPS_DIR=<a build's _deps>
#         [-DENGINE_DIR=<another engine checkout, to compare the objects>] ["-DMODULES=pad;platform"]
#   make -C <build dir>
# The game's directory and the third-party sources (a game's build/_deps, already downloaded) are only read. The compile options
# are the ones both games' exactness depends on. A game's own build and gate remain its proof.
cmake_minimum_required(VERSION 3.24)
project(rac-engine-build-test LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
set(ENGINE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../.. CACHE PATH "the engine checkout to compile")
add_compile_options(-Wall -Wextra -Wpedantic -frounding-math -ffp-contract=off -fno-strict-aliasing)

# the games' third-party targets, as headers only (the engine's objects are compiled, never linked)
# NO_GL=ON: a game without GLFW, OpenGL or Dear ImGui (rac2's and Deadlocked's SDL3): no glad, glfw or imgui target, and the
# knobs that need none of them (RAC_KNOB_PROFILER_GL, RAC_KNOB_VK_GLFW, RAC_KNOB_VK_IMGUI 0) given to the description
option(NO_GL "the modules without glad, glfw and imgui (their knobs 0)" OFF)
if(NO_GL)
    set(RAC_KNOB_PROFILER_GL 0)
    set(RAC_KNOB_VK_GLFW 0)
    set(RAC_KNOB_VK_IMGUI 0)
else()
    add_library(glad INTERFACE)
    target_include_directories(glad SYSTEM INTERFACE ${GAME_DIR}/third_party/glad/include)
    add_library(glfw INTERFACE)
    target_include_directories(glfw SYSTEM INTERFACE ${DEPS_DIR}/glfw-src/include)
    add_library(imgui INTERFACE)
    target_include_directories(imgui SYSTEM INTERFACE ${DEPS_DIR}/imgui-src ${DEPS_DIR}/imgui-src/backends)
    target_compile_definitions(imgui INTERFACE IMGUI_IMPL_VULKAN_USE_VOLK=1)
    target_link_libraries(imgui INTERFACE volk)
endif()
# (ps2 group iop) the game's 989snd, its headers
if(EXISTS ${GAME_DIR}/third_party/989snd)
    add_library(opengoal_989snd INTERFACE)
    target_include_directories(opengoal_989snd SYSTEM INTERFACE ${GAME_DIR}/third_party/989snd)
endif()
# (ps2 group movie) FFmpeg's libavcodec, when pkg-config finds it (the games' rule)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(FFMPEG_AVCODEC QUIET IMPORTED_TARGET libavcodec libavutil)
    if(FFMPEG_AVCODEC_FOUND)
        add_library(ffmpeg_avcodec INTERFACE)
        target_link_libraries(ffmpeg_avcodec INTERFACE PkgConfig::FFMPEG_AVCODEC)
    endif()
endif()
add_library(volk INTERFACE)
target_include_directories(volk SYSTEM INTERFACE ${DEPS_DIR}/volk-src ${DEPS_DIR}/vulkan_headers-src/include)
target_compile_definitions(volk INTERFACE VK_NO_PROTOTYPES)

if(DEFINED MODULES)
    set(RAC_GAME_MODULES ${MODULES})
endif()
include(${CMAKE_CURRENT_SOURCE_DIR}/${GAME}.cmake)
# the CPU switch every game has (cmake/RacArch.cmake): -DRAC_ARCH=x86-64-v3 to build the modules for it; unset, nothing added
if(EXISTS ${ENGINE_DIR}/cmake/RacArch.cmake)
    include(${ENGINE_DIR}/cmake/RacArch.cmake)
    rac_engine_arch()
endif()
add_subdirectory(${ENGINE_DIR} engine)

# the description as the engine's .cpp files see it (prefix, views, players), checked at compile time (an engine with
# rac/core/game.h only; -DEXPECT_VIEWS=n -DEXPECT_PLAYERS=m with RAC_GAME_MAX_VIEWS / _PLAYERS given)
if(EXISTS ${ENGINE_DIR}/src/rac/core/game.h)
    add_library(rac_description_check OBJECT ${CMAKE_CURRENT_SOURCE_DIR}/description_check.cpp)
    target_link_libraries(rac_description_check PRIVATE rac_game_config rac::core)
    if(DEFINED EXPECT_VIEWS)
        target_compile_definitions(rac_description_check PRIVATE EXPECT_VIEWS=${EXPECT_VIEWS} EXPECT_PLAYERS=${EXPECT_PLAYERS})
    endif()
endif()
