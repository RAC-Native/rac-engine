# tests/anim: rac::anim (docs/shared-anim.md) on animation jobs it makes up itself (no game data):
#   cmake -S tests/anim -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
# With a game's own code at hand, every job against the original, run by the EE interpreter (nothing of it is kept):
#   <build dir>/pose_test <game 1..4> <image file> <its EE address, hex> [jobs] [seed]
cmake_minimum_required(VERSION 3.24)
project(rac-engine-anim-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic -frounding-math -ffp-contract=off -fno-strict-aliasing)

# a description of no real game (prefix and names only the test reads)
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME animtest)
set(RAC_GAME_APP_NAME animtest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE animtest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES anim)
set(RAC_KNOB_COROUTINE 0)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
set(RAC_GAME_PS2_GROUPS ee_memory ee_interp vu_interp xgkick)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(pose_test pose_test.cpp)
target_link_libraries(pose_test PRIVATE rac::anim)
foreach(_g 1 2 3 4)
    add_test(NAME pose_rac${_g} COMMAND pose_test ${_g})
endforeach()
