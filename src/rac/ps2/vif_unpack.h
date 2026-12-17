// rac/ps2/vif_unpack.h, group vif_unpack: rac3's (acdd3f4), rac2's and Deadlocked's the same (docs/a5.md "Groups")
#ifndef RAC3_RUNTIME_VU_VIF_UNPACK_H
#define RAC3_RUNTIME_VU_VIF_UNPACK_H

#include <cstdint>
#include <cstddef>
#include <vector>
#include <rac/ps2/vu_interpreter.h>

namespace RAC_PS2_NS {

struct VifState {
    uint32_t mask;
    uint32_t r0, r1, r2, r3;
    uint32_t c0, c1, c2, c3;
    uint32_t mode;

    VifState() : mask(0), r0(0), r1(0), r2(0), r3(0), c0(0), c1(0), c2(0), c3(0), mode(0) {}
};

/**
 * unpack_vifcode
 * Parses a VIFcode stream containing UNPACK, STMASK, STROW, STCOL commands
 * and writes the unpacked data directly into the provided VUState memory.
 */
void unpack_vifcode(VUState& vu_state, VifState& vif_state, const uint8_t* stream, size_t size);

} // namespace RAC_PS2_NS

#endif // RAC3_RUNTIME_VU_VIF_UNPACK_H
