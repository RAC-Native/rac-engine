# tools/net_server: rac-net-server, the headless server anyone can run (docs/online.md section 9.14). Built on its own, like
# tests/net, with a neutral description and only the `net` module; no game, no game data, no graphics.
#   cmake -S tools/net_server -B <build dir> && cmake --build <build dir>
#   <build dir>/rac-net-server --help
cmake_minimum_required(VERSION 3.24)
project(rac-net-server LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
if(MSVC)
    add_compile_options(/W4)
else()
    add_compile_options(-Wall -Wextra -Wpedantic -frounding-math -ffp-contract=off -fno-strict-aliasing)
endif()

# a neutral description: the server serves any game by its id (--game-id), it runs none
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME netserver)
set(RAC_GAME_APP_NAME rac-net-server)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE netserver)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES net)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

add_executable(rac-net-server main.cpp)
target_link_libraries(rac-net-server PRIVATE rac::net)
target_include_directories(rac-net-server PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
