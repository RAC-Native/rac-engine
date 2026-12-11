# src/rac/mtl: rac::gpu::Device on Metal (rac/mtl/gpu_metal_device.{h,mm}, docs/gpu-device.md). Objective-C++ with ARC.
# RAC_KNOB_MTL_GPU_DEVICE (optional, unset: 0): 1 on Apple builds the device (and links Metal and Foundation); elsewhere, or 0,
# the module is its headers only and nothing is compiled. Its self-test: tests/gpu_metal/run.sh (macOS CI, .github/workflows/gpu.yml).
if(DEFINED RAC_KNOB_MTL_GPU_DEVICE AND NOT "${RAC_KNOB_MTL_GPU_DEVICE}" MATCHES "^[01]$")
    message(FATAL_ERROR "rac-engine: RAC_KNOB_MTL_GPU_DEVICE is '${RAC_KNOB_MTL_GPU_DEVICE}' (0 or 1: src/rac/mtl/CMakeLists.txt).")
endif()
if(APPLE AND RAC_KNOB_MTL_GPU_DEVICE)
    enable_language(OBJCXX)
    rac_engine_add_module(mtl SOURCES gpu_metal_device.mm DEPS "-framework Metal" "-framework Foundation")
    target_compile_options(rac_mtl PRIVATE -fobjc-arc)
else()
    rac_engine_add_module(mtl)
endif()
