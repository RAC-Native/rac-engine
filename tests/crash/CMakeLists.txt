# tests/crash: rac::crash on a program that crashes on purpose, one way after the other (docs/crash-reports.md):
#   cmake -S tests/crash -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
# The program starts itself once for each crash and reads what it left. On Linux and macOS the message goes to a stand-in for the
# desktop's dialog program; to see the real one: RAC1_CRASH_DIR=/tmp/reports crash_test read
cmake_minimum_required(VERSION 3.20)
project(rac-engine-crash-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

set(RAC_GAME_ID 1)
set(RAC_GAME_NAME crashtest)
set(RAC_GAME_APP_NAME crashtest)
set(RAC_GAME_ENV_PREFIX RAC1_)
set(RAC_GAME_NAMESPACE crashtest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES crash)
set(RAC_KNOB_COROUTINE 1)          # (platform, which crash needs: the hand-written switch, a crash on the game's own stack)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
find_package(Threads REQUIRED)
add_executable(crash_test crash_test.cpp)
target_link_libraries(crash_test PRIVATE rac::crash rac::platform Threads::Threads)
if(WIN32)
    target_link_libraries(crash_test PRIVATE dxgi)
endif()
if(MINGW)
    target_link_options(crash_test PRIVATE -static)
endif()
add_test(NAME crash COMMAND crash_test all ${CMAKE_CURRENT_BINARY_DIR}/scratch)
