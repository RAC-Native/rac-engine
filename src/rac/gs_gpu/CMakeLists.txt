# src/rac/gs_gpu: the GS drawn on the GPU (docs/gs.md sections 9 and 10): rac2's GPU core (rac/gs_gpu/gs_core.{h,cpp}, at polish
# 9883cd7) in namespace rac::gs_gpu, on the replica (rac::gs), its device rac::gpu::Device through rac/gs_gpu/gs_facade_device.{h,cpp}.
# Opt-in (RAC_ENGINE_OPT_IN_MODULES), separate from gs so a game that takes the replica alone (the Wii U, devkitPPC) takes none of
# this. The game sets the hooks (rac/gs_gpu/gs_hooks.h). RAC_GS_GPU_MRP (0 here): rac2's MRP paths, compiled out.
# Env (RAC_ENV): SCALE and the core's testing switches (gs_core.cpp; most of them the MRP's, inert with it off).
rac_engine_add_module(gs_gpu SOURCES gs_core.cpp gs_hooks.cpp gs_facade_device.cpp DEPS rac::gs)
