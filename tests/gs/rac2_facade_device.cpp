// docs/gs.md G2b stage 1: rac2's own core (rac2::render, from the archive) on the engine's facade device -- the engine's
// src/rac/gs_gpu/gs_facade_device.cpp itself, built for rac2's GsDevice (gs_device.h, the same at 9883cd7): one source for both.
#include "render/gs/gs_device.h"

#define RAC_GS_GPU_DEVICE_NS rac2::render
#include "../../src/rac/gs_gpu/gs_facade_device.cpp"
