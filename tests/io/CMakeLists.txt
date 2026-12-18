# tests/io: rac::io's disc reader on an image it makes itself (no game data), with a stand-in description:
#   cmake -S tests/io -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
# Against the games' own readers on real discs: tests/io/compare.sh.
cmake_minimum_required(VERSION 3.24)
project(rac-engine-io-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

# a description of no real game (prefix and names only the test reads)
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME iotest)
set(RAC_GAME_APP_NAME iotest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE iotest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES io)
set(RAC_KNOB_COROUTINE 0)          # (platform, which io needs: a stand-in game, rac3's forms)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(iso_test iso_test.cpp)
target_link_libraries(iso_test PRIVATE rac::io)
add_test(NAME iso9660 COMMAND iso_test ${CMAKE_CURRENT_BINARY_DIR}/scratch)
