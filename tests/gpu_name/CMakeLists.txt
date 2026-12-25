# tests/gpu_name: rac/vk/gpu_name.h, the GPU row's names (a header alone: no engine module built, no Vulkan):
#   cmake -S tests/gpu_name -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
cmake_minimum_required(VERSION 3.24)
project(rac-engine-gpu-name-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wpedantic)

enable_testing()
add_executable(gpu_name_test gpu_name_test.cpp)
target_include_directories(gpu_name_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
add_test(NAME gpu_name COMMAND gpu_name_test)
