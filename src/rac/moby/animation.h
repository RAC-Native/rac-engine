#pragma once
#include <rac/moby/view.h>

namespace RAC_PS2_NS::moby {

// Two keys in the moby's animation. Each points into a sequence in the
// class, except that a captured pose may stand in for the first key.
template <class G> class Animation {
    Moby<G> object_;
    uint32_t base() const { return object_.address() + G::kAnim; }

  public:
    explicit Animation(Moby<G> m) : object_(m) { static_assert(G::kGame >= 1 && G::kGame <= 3); }
    auto key(unsigned i) const { return Ref<uint8_t>(base() + i); }
    auto sequence(unsigned i) const { return Ref<uint8_t>(base() + 2 + i); }
    auto elapsed() const { return Ref<float>(base() + 4); }
    auto time() const { return Ref<float>(base() + 0x0c); }
    auto playback() const { return Ref<uint8_t>(base() + 0x20); }
    auto layers() const { return Ref<uint32_t>(base() + 0x10); }
    auto overrides() const { return Ref<uint32_t>(base() + 0x14); }
    auto frame(unsigned i) const { return Ref<uint32_t>(base() + 0x18 + 4 * i); }
    auto root() const { return Ref<uint8_t>(base() + 0x2c); }
    auto flags() const { return Ref<uint8_t>(base() + 0x2e); }
    uint32_t slot(unsigned i) const { return object_.class_record() + sequence(i) * 4u; }
};

struct FramePair {
    uint32_t first_offset, first, second_slot, second_offset, second_entry, second;
    bool captured;
};

// 24ebc0 / 3062a8 / 436350. Keep the reads after the preceding writes:
// the sequence pointer and either key can live in the destination.
template <class G> inline FramePair moby_anim_frames(Moby<G> m, uint32_t captures) {
    const Animation<G> a(m);
    FramePair p{};
    p.captured = a.sequence(0) == 0xff;
    if (p.captured) {
        p.first = captures + a.key(0) * 0x800u;
        a.root() = 0xff;
        a.flags() = 0;
        a.frame(0) = p.first;
    } else {
        const auto sequence = a.slot(0) + 0x48;
        p.first_offset = a.key(0) * 4u;
        p.first = ee_read<uint32_t>(ee_read<uint32_t>(sequence) + p.first_offset + 0x1c);
        a.frame(0) = p.first;
        a.flags() = ee_read<uint8_t>(ee_read<uint32_t>(sequence) + 0x12);
        a.root() = ee_read<uint8_t>(ee_read<uint32_t>(sequence) + 0x11);
    }
    p.second_slot = a.slot(1);
    p.second_offset = a.key(1) * 4u;
    p.second_entry = ee_read<uint32_t>(p.second_slot + 0x48) + p.second_offset;
    p.second = ee_read<uint32_t>(p.second_entry + 0x1c);
    a.frame(1) = p.second;
    return p;
}

}  // namespace RAC_PS2_NS::moby
