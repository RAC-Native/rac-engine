# tests/pad: rac::pad's chooser (which gamepad each player plays with, docs/pad-choose.md) with pads made up (no device), and the
# reports a DualSense and a DualShock 4 are sent and send:
#   cmake -S tests/pad -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-pad-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

set(RAC_GAME_ID 1)
set(RAC_GAME_NAME padtest)
set(RAC_GAME_APP_NAME padtest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE padtest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES pad)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(reports_test reports_test.cpp)
target_link_libraries(reports_test PRIVATE rac::pad)
add_test(NAME reports COMMAND reports_test ${CMAKE_CURRENT_BINARY_DIR}/scratch)
add_executable(lights_test lights_test.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../../src/rac/pad/pad_lights.cpp)  # (its dualsense.h: the test's)
target_include_directories(lights_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
add_test(NAME lights COMMAND lights_test)
add_executable(choose_test choose_test.cpp)
target_link_libraries(choose_test PRIVATE rac::pad)
target_include_directories(choose_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../net)
add_test(NAME choose COMMAND choose_test)
