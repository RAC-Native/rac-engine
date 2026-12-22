// What a game's GS device does beyond GsDevice (gs_device.h), for Deadlocked's additions to the core (docs/gs.md section 6,
// docs/gs-device-extras.md). A game hands it to the core next to its device (create_gs_core's `extras`); none, the default,
// and the core does exactly what it does without this header. GsDevice itself is not changed: rac2's devices keep their
// objects. A device may implement both classes (one object, given to the core twice).
//
// Everything here runs on the drawing's thread, as GsDevice's calls do, in the order the core makes them.
#pragma once

#include <rac/gs_gpu/gs_device.h>

#include <cstdint>
#include <vector>

namespace rac::gs_gpu {

class GsDeviceExtras {
public:
    virtual ~GsDeviceExtras() = default;

    // ---- the widened view (a picture wider than 4:3, Hor+) ----
    // How many times as wide as the GS's frame the picture is (1: as it is), asked at each vsync: from the next frame the targets
    // at least 256 pixels wide take margins beside the frame, which what the GS's scissor would let through, were it wider, draws.
    virtual float widen() { return 1.0f; }
    // The picture just published (GsRenderer::picture): its shape on the television, 4:3 times the widening the targets had
    virtual void picture_aspect(float aspect) { (void)aspect; }
    // Rectangles of one target's pixels to other places of another's (the same scale): from[i] of `from_image` to at[i]'s corner.
    // (A target taken over by one of another width over the same memory: its pages moved, not downloaded.) False: not done (the
    // core then goes through the local memory, as without extras).
    virtual bool move_regions(GsImage* from_image, GsImage* to_image, const std::vector<GsRect>& from, const std::vector<GsRect>& at) {
        (void)from_image, (void)to_image, (void)from, (void)at;
        return false;
    }

    // ---- the depth read as colour (a texture whose blocks a depth buffer holds: Deadlocked's fog, glow and haze) ----
    // A depth image's values, their 32 bits as they are (a float: Z / 2^32), into a Copy image of its size, through `via` (a
    // Storage buffer, 4 bytes a pixel); then the copy sampled. False: not done (the depth read back through the local memory).
    virtual bool copy_depth(GsImage* depth, GsImage* copy, GsBuffer* via) {
        (void)depth, (void)copy, (void)via;
        return false;
    }

    // ---- the composite (another device drawing into the core's targets on the same GPU, docs/gs.md section 6) ----
    // A target's or depth's image for that device (vk: its shared image); the command buffer being recorded; what the device keeps
    // bound forgotten (the other device's commands recorded in between). Null: no composite.
    virtual const void* native(GsImage* im) {
        (void)im;
        return nullptr;
    }
    virtual const void* native_cmd() { return nullptr; }
    virtual void forget_bound() {}
};

}  // namespace rac::gs_gpu
