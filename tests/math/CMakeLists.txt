# tests/math: rac::math (docs/shared-math.md) on vectors, matrices and angles it makes up itself (no game data):
#   cmake -S tests/math -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
# With a game's own code at hand, every function against the original's, run by the EE interpreter (nothing of it is kept):
#   <build dir>/math_test <game 1..4> <image file> <its EE address, hex> [cases per function] [seed] [only]
cmake_minimum_required(VERSION 3.24)
project(rac-engine-math-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic -frounding-math -ffp-contract=off -fno-strict-aliasing)

# a description of no real game (prefix and names only the test reads)
set(RAC_GAME_ID 1)
set(RAC_GAME_NAME mathtest)
set(RAC_GAME_APP_NAME mathtest)
set(RAC_GAME_ENV_PREFIX RAC9_)
set(RAC_GAME_NAMESPACE mathtest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES math)
set(RAC_KNOB_COROUTINE 0)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
set(RAC_GAME_PS2_GROUPS ee_memory ee_interp vu_interp xgkick)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(math_test math_test.cpp)
target_link_libraries(math_test PRIVATE rac::math)
foreach(_g 1 2 3 4)
    add_test(NAME math_rac${_g} COMMAND math_test ${_g})
endforeach()
