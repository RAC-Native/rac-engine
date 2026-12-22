# tests/fur: rac::fur (docs/fur.md) on a groom it makes up itself (no game data):
#   cmake -S tests/fur -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-fur-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

# a description of no real game (prefix and names only the test reads)
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME furtest)
set(RAC_GAME_APP_NAME furtest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE furtest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES fur)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(groom_test groom_test.cpp)
target_link_libraries(groom_test PRIVATE rac::fur)
add_test(NAME groom COMMAND groom_test)
