#pragma once
#include <rac/moby/view.h>

namespace RAC_PS2_NS::moby {

// Components in their final bit positions. The original combines whole
// register values, so a negative or oversized argument can affect other
// channels. Only the getter masks individual bytes.
struct ColourParts {
    uint64_t base, first, second, third;
    uint64_t word() const { return base | first | second | third; }
};

inline ColourParts moby_set_color_packed(Ref<uint64_t> dst, uint64_t high, uint64_t low, uint64_t next, uint64_t blend) {
    const ColourParts parts{low, high << 32, next << 8, blend << 16};
    dst = parts.word();
    return parts;
}

inline ColourParts moby_set_color_hi(Ref<uint64_t> dst, uint64_t a, uint64_t b, uint64_t c) {
    const ColourParts parts{dst & 0xffffffffu, a << 32, b << 40, c << 48};
    dst = parts.word();
    return parts;
}

struct ColourHigh {
    uint64_t word;
    uint32_t first() const { return (word >> 32) & 255; }
    uint32_t second() const { return (word >> 40) & 255; }
    uint32_t third() const { return (word >> 48) & 255; }

    // Snapshot before any store. Outputs may alias the source or each other.
    void store(uint32_t a, uint32_t b, uint32_t c) const {
        ee_write(a, first());
        ee_write(b, second());
        ee_write(c, third());
    }
};

inline ColourHigh moby_get_color_hi(Ref<uint64_t> src) { return {src}; }

}  // namespace RAC_PS2_NS::moby
