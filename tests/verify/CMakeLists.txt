# tests/verify: the behaviour trace's file (rac/verify/trace.h), written here from made up frames, and the tool that reads it
# (tools/behav_trace/verify_trace.py). No game data:
#   cmake -S tests/verify -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-verify-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(RAC_GAME_ID 3)
set(RAC_GAME_NAME verifytest)
set(RAC_GAME_APP_NAME verifytest)
set(RAC_GAME_ENV_PREFIX RAC3_)
set(RAC_GAME_NAMESPACE verifytest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES verify)
set(RAC_KNOB_COROUTINE 0)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(trace_test trace_test.cpp)
target_link_libraries(trace_test PRIVATE rac::verify)
add_test(NAME trace COMMAND trace_test ${CMAKE_CURRENT_BINARY_DIR}/made)
add_test(NAME trace_read COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/read_trace.py ${CMAKE_CURRENT_BINARY_DIR}/made)
set_tests_properties(trace PROPERTIES FIXTURES_SETUP made ENVIRONMENT "RAC3_BEHAV_TRACE=${CMAKE_CURRENT_BINARY_DIR}/made.r1bt")
set_tests_properties(trace_read PROPERTIES FIXTURES_REQUIRED made)
