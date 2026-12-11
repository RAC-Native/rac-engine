// The GS core's device on rac::gpu::Device (gs_facade_device.cpp): the core's drawing on any device the facade has.
//
// The shaders are rac2's GS shaders on the facade's bindings (facade_shaders.py makes them, rac_gs_gpu_facade_shaders embeds them: gs_facade_shaders.h from rac2's: the frame at
// binding 9, the target's pixel at set 1 binding 0, the CLUT in the inline data at 10; nothing else changed), each by its id:
#pragma once

#include <rac/facade/gpu_device.h>
#include <rac/gs_gpu/gs_device.h>

#include <memory>
#include <vector>

namespace rac::gs_gpu::facade {

enum : rac::gpu::ShaderId {
    kVert = 1,   // gs.vert (gs_vert.glsl)
    kFrag = 2,   // gs.frag
    kEarly = 3,  // gs_early.frag (kGsPipeEarlyZ)
    kFetch = 4,  // gs_fetch.frag (kGsPipeFetch: the texture is the target's pixel)
    kDst = 5,    // gs_dst.frag (kGsPipeDst: a texture and the target's pixel)
    // (the MRP's frame, init_mrp: both given, or no MRP; G4.4)
    kMrpGs = 6,   // mrp_gs.vert (kGsPipeMrp: the depth from 1 / w)
    kMrpGsz = 7,  // mrp_gsz.vert (kGsPipeMrpZ: the depth from the GS's Z through the frame's fit)
    // (the ties' vertices on the GPU, G4.4b: init's tie with tie.vert, init_mrp's with mrp_tie.vert; mrp_tie_inst.vert: instanced)
    kTie = 8,         // tie.vert (kGsPipeTie)
    kMrpTie = 9,      // mrp_tie.vert (kGsPipeTie | kGsPipeMrp)
    kMrpTieInst = 10, // mrp_tie_inst.vert (kGsPipeTie | kGsPipeMrp | kGsPipeInst)
    // (the MRP's tfrags on the GPU, G4.4c: a compute shader, its group 64 x 1 x 1; a device with Caps::prologue, a module built
    // with the MRP)
    kTfragComp = 11,  // mrp_tfrag.comp
    // (the MRP's 3D with a texture of its own, kGsPipeSimple: both, or neither)
    kSimple = 12,       // gs_simple.frag
    kSimpleEarly = 13,  // gs_simple_early.frag (with kGsPipeEarlyZ)
    // (the MRP's ambient occlusion, docs/mrp-ao.md, G4.4d: all four, a device with Caps::color_formats, or none)
    kMrpAo = 14,       // mrp_ao.vert (a triangle over the viewport)
    kMrpMxaoPyr = 15,  // mrp_mxao_pyr.frag (the pyramid's level 1)
    kMrpMxao = 16,     // mrp_mxao.frag (the occlusion)
    kMrpAoBlur = 17,   // mrp_ao_blur.frag (the blurs, and the last multiplying the target)
};

// What the game tells the facade about its window's renderer
struct Options {
    // the renderer shows a picture's top rows only (GpuPicture's v1, rac2's draw_picture_quad): present_view may hand it the MRP's
    // target itself. -1: as the device's API (Vulkan yes -- rac2's vk_renderer reads v1 --, Metal no until its renderer does);
    // RAC_FACADE_PRESENT_VIEW overrides both
    int picture_rows = -1;
};

// The device over `d` (made, not initialised: the core does it, with the shaders `blobs`, ids above, and one vertex layout).
// `d` outlives it.
std::unique_ptr<GsDevice> make_device(rac::gpu::Device& d, std::vector<rac::gpu::ShaderBlob> blobs, Options opt = {});
// The same owning `d` (destroyed after it): a game's switch to the facade in one line (docs/gs-g6.md layer 2, step 4), e.g. on
// Vulkan create_gs_core(make_device(rac::vk::create_gpu_device(its context), embedded_shaders()), error) -- the shaders from
// <rac/gs_gpu/gs_facade_shaders.h>. A null `d`: null.
std::unique_ptr<GsDevice> make_device(std::unique_ptr<rac::gpu::Device> d, std::vector<rac::gpu::ShaderBlob> blobs, Options opt = {});

}  // namespace rac::gs_gpu::facade
