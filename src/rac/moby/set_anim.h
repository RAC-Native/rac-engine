#pragma once
#include <rac/moby/animation.h>

namespace RAC_PS2_NS::moby {

struct SelectedAnimation {
    FramePair keys;
    uint32_t slot, sequence, root;
    float time;
};

// 2577c8 / 310060 / 441ba0. The comparison uses the full signed
// argument, then the next key wraps to a byte before clamping.
template <class G>
inline SelectedAnimation moby_set_anim(Moby<G> m, uint32_t set, int64_t frame, uint32_t captures) {
    const Animation<G> a(m);
    const auto slot = m.class_record() + set * 4u;
    const auto count = ee_read<uint8_t>(ee_read<uint32_t>(slot + 0x48) + 0x10);
    a.sequence(0) = set;
    const uint32_t first = frame < count ? uint32_t(frame) : uint32_t(count) - 1;
    a.key(0) = first;
    a.key(1) = first + 1;
    const int last = ee_read<uint8_t>(ee_read<uint32_t>(slot + 0x48) + 0x10) - 1;
    if (last < a.key(1)) a.key(1) = last;
    const auto current = m.class_record() + set * 4u;
    a.sequence(1) = set;
    if constexpr (G::kResetBlendTime) a.elapsed() = 0.0f;
    if (a.key(1) >= ee_read<uint8_t>(ee_read<uint32_t>(current + 0x48) + 0x10)) a.key(1) = 0;
    SelectedAnimation result{};
    result.keys = moby_anim_frames(m, captures);
    result.time = ee_read<float>(a.frame(0));
    const auto flags = a.playback() & 0xfd;
    if constexpr (!G::kRefreshSequenceRoot) {
        a.playback() = flags;
        a.time() = result.time;
    } else {
        result.slot = m.class_record() + set * 4u;
        a.time() = result.time;
        a.playback() = flags;
        result.sequence = ee_read<uint32_t>(result.slot + 0x48);
        result.root = ee_read<uint8_t>(result.sequence + 0x11);
        a.root() = result.root;
    }
    return result;
}

}  // namespace RAC_PS2_NS::moby
