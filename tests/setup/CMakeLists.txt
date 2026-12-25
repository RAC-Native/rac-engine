# tests/setup: tools/rac_setup (docs/setup.md), with a toy game, its repository and its engine's made in a temporary folder and
# GitHub played by a local server. Python and git alone:
#   python3 tests/setup/setup_test.py        or, as tests/run_all.py does:
#   cmake -S tests/setup -B <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-setup-test LANGUAGES NONE)
find_package(Python3 3.8 COMPONENTS Interpreter)
enable_testing()
if(Python3_FOUND)
    add_test(NAME setup COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/setup_test.py)
    # (skipped without PowerShell, pacman, repo-add and bsdtar, or when not root)
    add_test(NAME toolchain COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/toolchain_test.py)
else()
    message(STATUS "no Python: the setup's test is skipped")
endif()
