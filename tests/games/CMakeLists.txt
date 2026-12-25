# tests/games: rac::games on folders, launcher files and disc images made here (no game data), with a stand-in description:
#   cmake -S tests/games -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-games-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

# a description of no real game (prefix and names only the test reads)
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME gamestest)
set(RAC_GAME_APP_NAME gamestest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE gamestest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES games)
set(RAC_KNOB_COROUTINE 0)          # (platform, which games needs: a stand-in game, rac3's forms)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(installed_test installed_test.cpp)
target_link_libraries(installed_test PRIVATE rac::games rac::platform)
add_test(NAME installed COMMAND installed_test ${CMAKE_CURRENT_BINARY_DIR}/scratch)
