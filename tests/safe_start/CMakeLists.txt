# tests/safe_start: rac::safe_start (docs/crash-reports.md, "The next start"):
#   cmake -S tests/safe_start -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
# With GLFW installed (find_package glfw3) also ask_window: the real window. By hand:
#   RAC1_SAFE_MODE=ask ask_window          the question; it prints the answer
#   ask_window crash|kill|play <seconds>   a run that ends in that way; then `ask_window` asks, or does not
# run_window.py drives it with xdotool on an X display (Xvfb).
cmake_minimum_required(VERSION 3.20)
project(rac-engine-safe-start-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

set(RAC_GAME_ID 1)
set(RAC_GAME_NAME safetest)
set(RAC_GAME_APP_NAME safetest)
set(RAC_GAME_ENV_PREFIX RAC1_)
set(RAC_GAME_NAMESPACE safetest)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES safe_start)
set(RAC_KNOB_COROUTINE 1)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

enable_testing()
add_executable(safe_start_test safe_start_test.cpp)
target_link_libraries(safe_start_test PRIVATE rac::safe_start rac::glyphs)
if(MINGW)
    target_link_options(safe_start_test PRIVATE -static)
endif()
add_test(NAME safe_start COMMAND safe_start_test)

find_package(glfw3 QUIET)
if(glfw3_FOUND)
    add_executable(ask_window ask_window.cpp)
    target_link_libraries(ask_window PRIVATE rac::safe_start rac::crash rac::platform glfw)
    if(MINGW)
        target_link_options(ask_window PRIVATE -static)
    endif()
endif()
