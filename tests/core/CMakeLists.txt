# tests/core: the places a hero may come back at (rac/core/respawn.h), against a plain list kept here (tests/net/test_activity.cpp has
# its few cases by hand). No game data:
#   cmake -S tests/core -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-core-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra)

enable_testing()
add_executable(respawn_test respawn_test.cpp)
target_include_directories(respawn_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
add_test(NAME respawn COMMAND respawn_test)
