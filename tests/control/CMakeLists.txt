# tests/control: rac::control (docs/control-styles.md): the settings and their text, the profiles and a save's block,
# rac1's bytes both ways, the aim's state, the trigger remap, the shot, the triggers' feel, the menu rows:
#   cmake -S tests/control -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-control-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

set(RAC_GAME_ID 1)
set(RAC_GAME_NAME controltest)
set(RAC_GAME_APP_NAME controltest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE controltest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES control)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(control_test control_test.cpp)
target_link_libraries(control_test PRIVATE rac::control)
target_include_directories(control_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../net)
add_test(NAME control COMMAND control_test)
