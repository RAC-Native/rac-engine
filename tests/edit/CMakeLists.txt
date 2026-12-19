# tests/edit: rac::edit's link and clock with a stand-in game (no game data):
#   cmake -S tests/edit -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-edit-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

set(RAC_GAME_ID 1)
set(RAC_GAME_NAME edittest)
set(RAC_GAME_APP_NAME edittest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE edittest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES edit)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
find_package(Threads REQUIRED)
add_executable(edit_test edit_test.cpp)
target_link_libraries(edit_test PRIVATE rac::edit Threads::Threads)
add_test(NAME edit COMMAND edit_test)
