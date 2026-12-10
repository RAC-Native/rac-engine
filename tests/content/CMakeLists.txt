# tests/content: rac::content's resolver on folders it makes itself (no game data), with a stand-in description:
#   cmake -S tests/content -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-content-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

# a description of no real game (prefix and names only the test reads)
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME contenttest)
set(RAC_GAME_APP_NAME contenttest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE contenttest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES content)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(content_fs_test content_fs_test.cpp)
target_link_libraries(content_fs_test PRIVATE rac::content)
add_test(NAME content_fs COMMAND content_fs_test ${CMAKE_CURRENT_BINARY_DIR}/scratch)
