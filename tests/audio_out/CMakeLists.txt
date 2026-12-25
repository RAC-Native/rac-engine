# tests/audio_out: what a game puts between its sound and the device (docs/audio-output.md), no device and no game data:
#   cmake -S tests/audio_out -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-audio-out-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

set(RAC_GAME_ID 1)
set(RAC_GAME_NAME audioouttest)
set(RAC_GAME_APP_NAME audioouttest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE audioouttest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES audio)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)
find_package(Threads REQUIRED)

enable_testing()
add_executable(audio_out_test audio_out_test.cpp)
target_link_libraries(audio_out_test PRIVATE rac::audio Threads::Threads)
target_include_directories(audio_out_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../net)
add_test(NAME audio_out COMMAND audio_out_test)
