# tests/ps5: rac::platform run on the host it is built for, with a stand-in description and no game data. Made for the PS5 (a
# payload to send to the console's ELF loader); it runs on Linux and macOS too, which is what its expectations are checked on.
#   tools/ps5/setup-sdk.sh <sdk dir>
#   <sdk dir>/bin/prospero-cmake -S tests/ps5 -B <build dir> && cmake --build <build dir>
#   <sdk dir>/bin/prospero-deploy -h <the console's address> <build dir>/platform_smoke
cmake_minimum_required(VERSION 3.24)
project(rac-engine-ps5-test LANGUAGES C CXX ASM)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra -frounding-math -ffp-contract=off -fno-strict-aliasing)

set(RAC_GAME_ID 1)
set(RAC_GAME_NAME ps5test)
set(RAC_GAME_APP_NAME rac-ps5-test)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE ps5test)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES platform)
set(RAC_KNOB_COROUTINE 1)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
set(RAC_KNOB_THREAD_NAMES 1)
set(RAC_KNOB_FIBERS 1)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

find_package(Threads REQUIRED)
add_executable(platform_smoke platform_smoke.cpp)
target_link_libraries(platform_smoke PRIVATE rac::platform Threads::Threads)
