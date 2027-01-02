cmake_minimum_required(VERSION 3.24)
project(rac-engine-motion-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic -frounding-math -ffp-contract=off -fno-strict-aliasing)

# a description of no real game (prefix and names only the test reads)
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME motiontest)
set(RAC_GAME_APP_NAME motiontest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE motiontest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES motion)
set(RAC_KNOB_COROUTINE 0)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
set(RAC_GAME_PS2_GROUPS ee_memory)

include(FetchContent)
FetchContent_Declare(glm
    URL https://github.com/g-truc/glm/archive/refs/tags/1.0.1.tar.gz
    URL_HASH SHA256=9f3174561fd26904b23f0db5e560971cbf9b3cbda0b280f04d5c379d03bf234c
    SOURCE_SUBDIR _no_cmake)
FetchContent_MakeAvailable(glm)
add_library(glm_headers INTERFACE)
target_include_directories(glm_headers SYSTEM INTERFACE ${glm_SOURCE_DIR})
add_subdirectory(../.. engine)

enable_testing()
add_executable(motion_test motion_test.cpp)
target_link_libraries(motion_test PRIVATE rac::motion)
add_test(NAME motion COMMAND motion_test)
