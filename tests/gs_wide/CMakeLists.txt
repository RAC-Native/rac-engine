# tests/gs_wide: what the widened view asks of a primitive before it takes it into the margins (rac/gs_gpu/gs_wide.h). No device,
# no game data:
#   cmake -S tests/gs_wide -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-gs-wide-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra)

enable_testing()
add_executable(gs_wide_test gs_wide_test.cpp)
target_include_directories(gs_wide_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
add_test(NAME gs_wide COMMAND gs_wide_test)
