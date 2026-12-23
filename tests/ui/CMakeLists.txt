# tests/ui: rac::ui, the mouse in the games' menus (docs/menu-pointer.md): no window, no device:
#   cmake -S tests/ui -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-ui-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

set(RAC_GAME_ID 1)
set(RAC_GAME_NAME uitest)
set(RAC_GAME_APP_NAME uitest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE uitest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES ui)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(ui_test ui_test.cpp)
target_link_libraries(ui_test PRIVATE rac::ui)
target_include_directories(ui_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../net)
add_test(NAME ui COMMAND ui_test)
