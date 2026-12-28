# tests/progress: rac::progress (docs/progress.md) with planets made up, no game data:
#   cmake -S tests/progress -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-progress-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

set(RAC_GAME_ID 1)
set(RAC_GAME_NAME progresstest)
set(RAC_GAME_APP_NAME progresstest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE progresstest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES progress)
set(RAC_KNOB_COROUTINE 0)          # (platform, which progress needs: a stand-in game, rac3's forms)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(progress_test progress_test.cpp)
target_link_libraries(progress_test PRIVATE rac::progress rac::platform)
target_include_directories(progress_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../net)
add_test(NAME progress COMMAND progress_test ${CMAKE_CURRENT_BINARY_DIR}/scratch)
