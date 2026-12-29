# tests/collision: rac::collision (docs/shared-collision.md) on a level, mobys and queries it makes up itself (no game data):
#   cmake -S tests/collision -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
# With a game's own code at hand, the same queries against the original routines, run by the EE interpreter (nothing of it is kept):
#   <build dir>/collision_test <game 1..4> <image file> <its EE address, hex> [cases] [seed]
cmake_minimum_required(VERSION 3.24)
project(rac-engine-collision-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic -frounding-math -ffp-contract=off -fno-strict-aliasing)

# a description of no real game (prefix and names only the test reads)
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME collisiontest)
set(RAC_GAME_APP_NAME collisiontest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE collisiontest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES collision)
set(RAC_KNOB_COROUTINE 0)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
set(RAC_GAME_PS2_GROUPS ee_memory ee_interp vu_interp xgkick)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(collision_test collision_test.cpp)
target_link_libraries(collision_test PRIVATE rac::collision)
foreach(_g 1 2 3 4)
    add_test(NAME collision_rac${_g} COMMAND collision_test ${_g})
endforeach()
add_test(NAME collision_accessors_1 COMMAND collision_test 1 --accessors)
add_test(NAME collision_extra_target COMMAND collision_test 1 --extra-target)
