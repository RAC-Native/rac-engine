# tests/glyphs: rac::glyphs (docs/glyphs.md) on its own art (no game data):
#   cmake -S tests/glyphs -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-glyphs-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

# a description of no real game (prefix and names only the test reads)
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME glyphstest)
set(RAC_GAME_APP_NAME glyphstest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE glyphstest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES glyphs)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(glyphs_test glyphs_test.cpp)
target_link_libraries(glyphs_test PRIVATE rac::glyphs)
add_test(NAME glyphs COMMAND glyphs_test)
