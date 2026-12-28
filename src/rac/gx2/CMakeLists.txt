# src/rac/gx2: rac::gpu::Device on the Wii U's GX2 (rac/gx2/gpu_gx2_device.{h,cpp}, docs/gpu-device.md). Opt-in.
# RAC_KNOB_GX2_GPU_DEVICE (optional, unset: 0): 1 on a CafeOS build (devkitPPC + wut) compiles the device; elsewhere, or 0, the
# module is its header only and nothing is compiled. Its shaders: tools/gx2/gx2_shaders.py (CafeGLSL's glslcompiler), the game's
# to run and to put beside its data.
if(DEFINED RAC_KNOB_GX2_GPU_DEVICE AND NOT "${RAC_KNOB_GX2_GPU_DEVICE}" MATCHES "^[01]$")
    message(FATAL_ERROR "rac-engine: RAC_KNOB_GX2_GPU_DEVICE is '${RAC_KNOB_GX2_GPU_DEVICE}' (0 or 1: src/rac/gx2/CMakeLists.txt).")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "CafeOS" AND RAC_KNOB_GX2_GPU_DEVICE)
    rac_engine_add_module(gx2 SOURCES gpu_gx2_device.cpp)
else()
    rac_engine_add_module(gx2)
endif()
