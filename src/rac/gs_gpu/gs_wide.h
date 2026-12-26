// rac/gs_gpu/gs_wide.h: what the widened view (GsDeviceExtras::widen) asks of a primitive before it takes it into the margins,
// where a test can reach it without a device (tests/gs_wide).
#pragma once

#include <cstdint>

namespace rac::gs_gpu {

// A flat layer of triangles over the whole frame (GsCore::stretch): its depth test lets it draw over all that is there. ZTST ALWAYS
// (the haze, Deadlocked's), or GEQUAL / GREATER from the depth buffer's nearest value (Deadlocked's cutscene bars: black, untextured,
// z 0xfffff3 on a Z24 buffer, GEQUAL). `test` and `zbuf` are the GS's registers, `z` the layer's depth (all its vertices one).
// (orig: none; Deadlocked's cutscene bars, 26/12/2026)
inline bool flat_layer_over_all(std::uint64_t test, std::uint64_t zbuf, double z) {
    const unsigned ztst = static_cast<unsigned>(test >> 17) & 3u;
    if (ztst == 1) return true;                             // ALWAYS
    if (((test >> 16) & 1u) == 0 || (ztst != 2 && ztst != 3)) return false;  // (ZTE off reads ALWAYS on the GS: not seen, left as before)
    const unsigned psm = static_cast<unsigned>(zbuf >> 24) & 0xfu;             // 0 Z32, 1 Z24, 2 and 10 Z16
    const double top = psm == 0 ? 4294967295.0 : psm == 1 ? 16777215.0 : 65535.0;
    return z >= top - 255.0;  // (within 255 of the nearest: Deadlocked's 0xfffff3)
}

}  // namespace rac::gs_gpu
