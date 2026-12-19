// rac/scene/shadow_renderer.h: the shadows that are volumes (Shadows of rac/facade/scene.h), drawn natively on rac::gpu::Device
// (docs/native-engine.md, N4). Each pixel counts in the stencil the faces in front of what is drawn there, those towards the eye
// up, the others down: where more went in than came out, the surface is inside and is darkened, once however many overlap.
//
// The rendering is the caller's, with a stencil (ImageKind::DepthStencil, or a joined one) that this uses as its own; what is
// drawn after the shadows is not under them.
#pragma once

#include <rac/facade/gpu_device.h>
#include <rac/facade/scene.h>

#include <memory>

namespace rac::scene {

// The shaders this renderer needs in the device's table, from `first` on
enum ShadowShader : std::uint32_t {
    kShadowVert,       // shadow.vert
    kShadowCoverVert,  // shadow.vert, COVER
    kShadowFrag,       // shadow.frag
    kShadowShaders
};

class ShadowRenderer {
public:
    ShadowRenderer(gpu::Device& device, gpu::ShaderId first, int slots);
    ~ShadowRenderer();
    ShadowRenderer(const ShadowRenderer&) = delete;
    ShadowRenderer& operator=(const ShadowRenderer&) = delete;

    // Before a frame's draws, its slot already waited for: the faces go to the GPU. False: out of memory, no shadows this frame
    bool begin_frame(int slot, const Shadows& shadows);
    // Over what is drawn so far, in the rectangle of the target the viewport covers. False: this device or this rendering has no stencil
    bool draw(const View& view, const gpu::Rect& area);

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

}  // namespace rac::scene
