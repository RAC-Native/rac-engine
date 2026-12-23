// A software GS: draws the replica's primitives into its local memory as the GS would (GS User's Manual ch. 3 / 4),
// and reads the picture the PCRTC shows. The reference the GPU renderer is checked against, and the recompiled
// game's first picture.
//   - triangles (and strips / fans as the replica assembles them), sprites, lines, points
//   - Gouraud / flat colour, perspective (STQ) or UV texturing (nearest; CLAMP's four wrap modes), TFX's four
//     functions with TCC, fog
//   - the tests: scissor, alpha (ATST / AREF / AFAIL), destination alpha (DATE / DATM), depth (ZTE / ZTST / ZMSK)
//   - alpha blending (ALPHA's A / B / C / D and FIX, PABE), COLCLAMP, FBA, FBMSK
//   - frame formats CT32 / CT24 / CT16 / CT16S
// The depth buffer is kept beside the local memory (per ZBUF base, 32-bit), not in it.
// Bilinear filtering (TEX1 MMAG / MMIN) and mipmaps (the level per pixel by the LOD). Left out for now: dithering,
// antialiasing.
//
// From rac2-native-game's runtime/gs/gs_raster (polish 9883cd7), namespace rac2::gs; the depth buffers kept per replica (rac2:
// one set in the process). Env (RAC_ENV): NEAREST (no bilinear filtering), NO_MIP (level 0 only).
#pragma once

#include <rac/gs/gs_replica.h>

#include <cstdint>
#include <vector>

namespace rac::gs {

// Draws `p` into the local memory of `gs` (and notes the bytes it changed: gs.note_drawn).
void raster(Gs& gs, const Primitive& p);

// The PCRTC's picture: the privileged registers PMODE, DISPFB1 / 2, DISPLAY1 / 2 (as the game wrote them) and
// SMODE2 decide which buffer of the local memory is shown and its size. `rgba` gets w x h pixels (0xAABBGGRR);
// false when no circuit is on.
struct Pcrtc {
    uint64_t pmode = 0, smode2 = 0, dispfb1 = 0, display1 = 0, dispfb2 = 0, display2 = 0, bgcolor = 0;
};
bool read_display(const Gs& gs, const Pcrtc& crtc, std::vector<uint32_t>& rgba, int& w, int& h);

// The depth buffers raster() keeps for `gs` freed (the replica going away; the next raster() starts them again at 0)
void raster_forget(const Gs& gs);

}  // namespace rac::gs
