# The facade's shaders made by rac_gs_gpu_facade_shaders (src/rac/gs_gpu/FacadeShaders.cmake) from a rac2's GS shaders, embedded
# through gs_facade_shaders.h, against the same shaders compiled by hand (run_g2b.sh's way):
#   cmake -S tests/gs/facade_shaders_check -B <dir> -DRAC2_SHADERS=<rac2>/src/render/vk/shaders [-DVK_HEADERS=<dir>]
#   cmake --build <dir> && <dir>/facade_shaders_check <dir with the hand-made .spv files>
cmake_minimum_required(VERSION 3.22)
project(facade_shaders_check CXX)
set(CMAKE_CXX_STANDARD 20)
set(engine ${CMAKE_CURRENT_LIST_DIR}/../../..)
include(${engine}/src/rac/gs_gpu/FacadeShaders.cmake)
rac_gs_gpu_facade_shaders(check_shaders SHADERS_DIR ${RAC2_SHADERS} TARGET_ENV vulkan1.3)
add_executable(facade_shaders_check check.cpp)
target_include_directories(facade_shaders_check PRIVATE ${engine}/src ${CMAKE_CURRENT_LIST_DIR}/cfg)
target_link_libraries(facade_shaders_check PRIVATE check_shaders)
