#pragma once
#include <rac/moby/view.h>

namespace RAC_PS2_NS::moby {

struct ChainSelection {
    uint32_t table, highest, last;
    bool empty;
};

struct ChainResult {
    uint32_t source, destination, count;
};

// A chain is a list of joint indices. The masked evaluator needs the
// union of those lists, plus a sentinel on the highest terminal joint.
// Keep the terminal indices in order for the caller, including repeats.
class JointMask {
    uint32_t base_;

  public:
    explicit JointMask(uint32_t address) : base_(address) {}
    uint32_t address() const { return base_; }
    uint32_t matrix(uint32_t i) const {
        return 0x70000000u + 64u * ee_read<uint8_t>(base_ + 0x80 + i);
    }

    template <class G, class Id> ChainSelection select(Moby<G> m, int32_t count, Id id) const {
        const auto table = ee_read<uint32_t>(m.class_record() + 0x1c);
        for (unsigned offset = 0; offset < 0x80; offset += 16) ee_write(base_ + offset, EeQuad{});
        uint32_t highest = 0, joint;
        bool empty;
        int32_t i = 0;
        // The originals always visit the first chain and its first joint.
        do {
            const auto chain = ee_read<uint32_t>(table + 4 + 4u * id(i));
            const auto length = ee_read<uint16_t>(chain);
            empty = length == 0;
            uint32_t j = 0;
            do {
                joint = ee_read<uint8_t>(chain + 4 + j);
                ee_write<uint8_t>(base_ + joint, 1);
            } while (++j < length);
            ee_write<uint8_t>(base_ + 0x80 + i, joint);
            if (joint > highest) highest = joint;
        } while (++i < count);
        ee_write<uint8_t>(base_ + 0x7f, highest + 1);
        ee_write<uint8_t>(base_ + highest, 0xff);
        return {table, highest, joint, empty};
    }
};

enum class ChainOutput { Matrix, Position };

// 253fa0 / 30c158 / 43ce28 and 253e48 / 30c000 / 43ccd0.
// Read each result in full before writing it. A caller may also keep
// the destination in the scratchpad.
template <ChainOutput output, class G, class Evaluate>
inline ChainResult moby_chain_matrices(Moby<G> m, int32_t count, uint32_t ids, uint32_t dst, JointMask mask,
                                Evaluate evaluate) {
    const auto selected = mask.select(m, count, [ids](uint32_t i) { return ee_read<uint32_t>(ids + 4 * i); });
    evaluate(m, mask, selected);
    int32_t i = 0;
    uint32_t src;
    constexpr uint32_t stride = output == ChainOutput::Position ? 16 : 64;
    do {
        src = mask.matrix(i);
        if constexpr (output == ChainOutput::Position) {
            ee_write(dst & ~15u, ee_read<EeQuad>(src + 0x30));
        } else {
            const auto x = ee_read<EeQuad>(src);
            const auto y = ee_read<EeQuad>(src + 16);
            const auto z = ee_read<EeQuad>(src + 32);
            const auto w = ee_read<EeQuad>(src + 48);
            ee_write(dst & ~15u, x);
            ee_write((dst & ~15u) + 16, y);
            ee_write((dst & ~15u) + 32, z);
            ee_write((dst & ~15u) + 48, w);
        }
        dst += stride;
    } while (++i < count);
    return {src, dst - stride, uint32_t(i)};
}

}  // namespace RAC_PS2_NS::moby
