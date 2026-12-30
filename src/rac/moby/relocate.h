#pragma once
#include <rac/moby/view.h>

namespace RAC_PS2_NS::moby {

// 240658 / 2f4980 / 423db8. Return the sequence and the end of its
// frame table for callers that retain the original register values.
struct RelocatedSequence {
    uint32_t address, count, end;
};

inline RelocatedSequence moby_seq_relocate(uint32_t cls, uint32_t index) {
    const uint32_t sequence = ee_read<uint32_t>(cls + 0x48 + index * 4);
    const auto extra = Ref<uint32_t>(sequence + 0x14);
    if (extra) extra = sequence + extra;

    // Only the optional pointer above treats zero as absent.
    const uint32_t count = ee_read<uint8_t>(sequence + 0x10);
    uint32_t next = sequence + 0x1c;
    for (uint32_t i = 0; i < count; ++i, next += 4) {
        const auto frame = Ref<uint32_t>(next);
        frame = sequence + frame;
    }
    return {sequence, count, next};
}

}  // namespace RAC_PS2_NS::moby
