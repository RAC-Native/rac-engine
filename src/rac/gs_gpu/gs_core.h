// The GS on the GPU's core (gs_core.cpp), on any device (gs_device.h).
#pragma once

#include <rac/gs_gpu/gs_device.h>
#include <rac/gs_gpu/gs_renderer.h>

#include <memory>
#include <string>

namespace rac::gs_gpu {

// The GS drawn by `device` (made, not initialised: the core does it). RAC2_SCALE=<n> draws at n times the GS's resolution
// (set_scale changes it later). Null on failure, with the reason in `error`.
std::unique_ptr<GsRenderer> create_gs_core(std::unique_ptr<GsDevice> device, std::string& error);

}  // namespace rac::gs_gpu
