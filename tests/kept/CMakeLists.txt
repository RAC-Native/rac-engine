# tests/kept: rac::kept (docs/kept-settings.md), the settings kept with each saved game, on files made here:
#   cmake -S tests/kept -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-kept-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

set(RAC_GAME_ID 1)
set(RAC_GAME_NAME kepttest)
set(RAC_GAME_APP_NAME kepttest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE kepttest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES kept)
set(RAC_KNOB_COROUTINE 0)          # (platform, which kept needs)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(kept_test kept_test.cpp)
target_link_libraries(kept_test PRIVATE rac::kept)
add_test(NAME kept COMMAND kept_test ${CMAKE_CURRENT_BINARY_DIR}/scratch)
