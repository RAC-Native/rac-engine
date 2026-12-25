# tests/texel_order: rac::formats' in_rows against the GS's own memory (rac::gs), and the loops that unpack textures (rac::gs' decodes, a
# level's mips in rac::level) against the same done a texel at a time; no game data, with a stand-in description:
#   cmake -S tests/texel_order -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-texel-order-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic -frounding-math -ffp-contract=off -fno-strict-aliasing)  # (gs asks for the exact floats)

# a description of no real game (prefix and names only the test reads)
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME texelorder)
set(RAC_GAME_APP_NAME texelorder)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE texelorder)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES gs formats)
set(RAC_KNOB_COROUTINE 0)          # (platform: a stand-in game)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(texel_order_test texel_order_test.cpp)
target_link_libraries(texel_order_test PRIVATE rac::gs rac::formats)
add_test(NAME texel_order COMMAND texel_order_test)
add_executable(unpack_test unpack_test.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../../src/rac/level/mesh_builder.cpp)  # (not the module: it draws)
target_link_libraries(unpack_test PRIVATE rac::gs rac::formats)
add_test(NAME unpack COMMAND unpack_test)
