# src/rac/gs_gpu: the GS drawn on the GPU (docs/gs.md sections 9 and 10): rac2's GPU core (rac/gs_gpu/gs_core.{h,cpp}, at polish
# 9883cd7) in namespace rac::gs_gpu, on the replica (rac::gs), its device rac::gpu::Device through rac/gs_gpu/gs_facade_device.{h,cpp}.
# Opt-in (RAC_ENGINE_OPT_IN_MODULES), separate from gs so a game that takes the replica alone (the Wii U, devkitPPC) takes none of
# this. The game sets the hooks (rac/gs_gpu/gs_hooks.h).
# Env (RAC_ENV): SCALE and the core's testing switches (gs_core.cpp; most of them the MRP's, inert with it off).
# Two optional knobs, unset 0 (docs/gs-g6.md 0a, 0b):
#   RAC_KNOB_GS_GPU_MRP        1 rac2's MRP paths compiled in (RAC_GS_GPU_MRP): the game's header <rac_gs_gpu_mrp.h> gives its MRP's
#                              types as rac::gs_gpu::mrp:: (rac2's: tests/gs/g4/rac_gs_gpu_mrp.h), found in RAC_GAME_GS_GPU_MRP_DIRS
#                              (its include directories); the functions that read them are the game's gs_gpu::Hooks, so the
#                              module links none of the game's code. PUBLIC, the definition and the directories: the Hooks the
#                              game implements differ with it (rac_ps2's variants do the same, DESIGN.md).
#   RAC_KNOB_GS_GPU_PROFILER   1 the core's zone (the wait on a slot's fence) through rac::profiler: the game's zone list names
#                              kDrawFenceWait (rac2's does); 0 none
# The facade's shaders, embedded: rac_gs_gpu_facade_shaders (FacadeShaders.cmake; a function, nothing built unless called).
include(${CMAKE_CURRENT_LIST_DIR}/FacadeShaders.cmake)
set(_rac_gs_gpu_deps "")
if(RAC_KNOB_GS_GPU_PROFILER)
    set(_rac_gs_gpu_deps rac::profiler)
endif()
rac_engine_add_module(gs_gpu SOURCES gs_core.cpp gs_hooks.cpp gs_facade_device.cpp DEPS rac::gs rac::look PRIVATE_DEPS ${_rac_gs_gpu_deps})
foreach(_k RAC_KNOB_GS_GPU_MRP RAC_KNOB_GS_GPU_PROFILER)
    if(DEFINED ${_k} AND NOT "${${_k}}" MATCHES "^[01]$")
        message(FATAL_ERROR "rac-engine: ${_k} is '${${_k}}' (0 or 1: src/rac/gs_gpu/CMakeLists.txt).")
    endif()
endforeach()
if(RAC_KNOB_GS_GPU_MRP)
    if(NOT RAC_GAME_GS_GPU_MRP_DIRS)
        message(FATAL_ERROR "rac-engine: RAC_KNOB_GS_GPU_MRP 1 needs RAC_GAME_GS_GPU_MRP_DIRS, where <rac_gs_gpu_mrp.h> is.")
    endif()
    target_compile_definitions(rac_gs_gpu PUBLIC RAC_GS_GPU_MRP=1)
    target_include_directories(rac_gs_gpu PUBLIC ${RAC_GAME_GS_GPU_MRP_DIRS})
endif()
if(RAC_KNOB_GS_GPU_PROFILER)
    target_compile_definitions(rac_gs_gpu PRIVATE RAC_GS_GPU_PROFILER=1)
endif()
