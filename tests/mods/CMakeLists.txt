# tests/mods: rac::mods (docs/mods-menu.md) on mods it makes up itself (no game data):
#   cmake -S tests/mods -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-mods-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

# a description of no real game (prefix and names only the test reads)
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME modstest)
set(RAC_GAME_APP_NAME modstest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE modstest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_KNOB_COROUTINE 0)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
set(RAC_GAME_MODULES mods)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(mods_test mods_test.cpp)
target_link_libraries(mods_test PRIVATE rac::mods rac::content rac::platform)
add_test(NAME mods COMMAND mods_test ${CMAKE_CURRENT_BINARY_DIR}/scratch)
