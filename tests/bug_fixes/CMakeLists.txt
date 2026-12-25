# tests/bug_fixes: rac/settings/bug_fixes.h: the switches of a game's Bug Fixes page, their lines, the testing override:
#   cmake -S tests/bug_fixes -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-bug-fixes-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
    add_compile_options(/W4)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

enable_testing()
add_executable(bug_fixes_test bug_fixes_test.cpp)
target_include_directories(bug_fixes_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../src ${CMAKE_CURRENT_SOURCE_DIR}/../net)
find_package(Threads REQUIRED)
target_link_libraries(bug_fixes_test PRIVATE Threads::Threads)
add_test(NAME bug_fixes COMMAND bug_fixes_test)
