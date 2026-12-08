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
add_library(glad INTERFACE)
target_include_directories(glad SYSTEM INTERFACE ${GAME_DIR}/third_party/glad/include)
add_library(glfw INTERFACE)
target_include_directories(glfw SYSTEM INTERFACE ${DEPS_DIR}/glfw-src/include)
add_library(volk INTERFACE)
target_include_directories(volk SYSTEM INTERFACE ${DEPS_DIR}/volk-src ${DEPS_DIR}/vulkan_headers-src/include)
target_compile_definitions(volk INTERFACE VK_NO_PROTOTYPES)
add_library(imgui INTERFACE)
target_include_directories(imgui SYSTEM INTERFACE ${DEPS_DIR}/imgui-src ${DEPS_DIR}/imgui-src/backends)
target_compile_definitions(imgui INTERFACE IMGUI_IMPL_VULKAN_USE_VOLK=1)
target_link_libraries(imgui INTERFACE volk)

if(DEFINED MODULES)
    set(RAC_GAME_MODULES ${MODULES})
endif()
include(${CMAKE_CURRENT_SOURCE_DIR}/${GAME}.cmake)
add_subdirectory(${ENGINE_DIR} engine)
