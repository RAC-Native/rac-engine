# tests/water: rac::water (docs/water.md), the waves, the surface and the bodies:
#   cmake -S tests/water -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-water-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

# a description of no real game (prefix and names only the test reads)
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME watertest)
set(RAC_GAME_APP_NAME watertest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE watertest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES water)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(waves_test waves_test.cpp)
target_link_libraries(waves_test PRIVATE rac::water)
add_test(NAME waves COMMAND waves_test)

# What it costs, built as the games build the engine: a run by hand, not a test (bench.sh does it without CMake, an older commit too)
find_package(Threads REQUIRED)
add_executable(waves_bench waves_bench.cpp ../../src/rac/water/waves.cpp)
target_include_directories(waves_bench PRIVATE ../../src)
target_compile_options(waves_bench PRIVATE -O2 -frounding-math -ffp-contract=off -fno-strict-aliasing)
target_link_libraries(waves_bench PRIVATE Threads::Threads)
