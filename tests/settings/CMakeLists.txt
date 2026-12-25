# tests/settings: rac::settings (docs/options-menu.md, "Display and Graphics"): the rows' values, the file's text both ways, the
# games' files of today read, the file on the disk:
#   cmake -S tests/settings -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-settings-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

set(RAC_GAME_ID 1)
set(RAC_GAME_NAME settingstest)
set(RAC_GAME_APP_NAME settingstest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE settingstest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_KNOB_COROUTINE 0)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
set(RAC_GAME_MODULES settings platform)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(settings_test settings_test.cpp)
target_link_libraries(settings_test PRIVATE rac::settings)
target_include_directories(settings_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../net)
add_test(NAME settings COMMAND settings_test)
