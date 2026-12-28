#pragma once
#include <rac/math/fpu.h>
#include <rac/moby/animation.h>

namespace RAC_PS2_NS::moby {

class AnimationRecord {
    uint32_t ea_;

  public:
    explicit AnimationRecord(uint32_t address) : ea_(address) {}
    uint32_t address() const { return ea_; }
    auto count() const { return Ref<uint16_t>(ea_ + 2); }
    auto indices() const { return Ref<uint32_t>(ea_ + 0x0c); }
    auto output() const { return Ref<uint32_t>(ea_ + 0x10); }
    auto class_record() const { return Ref<uint32_t>(ea_ + 0x14); }
    auto frame(unsigned i) const { return Ref<uint32_t>(ea_ + 0x38 + 4 * i); }
    auto key(unsigned i) const { return Ref<uint8_t>(ea_ + 0x20 + i); }
    auto sequence(unsigned i) const { return Ref<uint8_t>(ea_ + 0x22 + i); }
    auto time() const { return Ref<float>(ea_ + 0x24); }
    auto speed() const { return Ref<float>(ea_ + 0x28); }
    auto rate() const { return Ref<float>(ea_ + 0x2c); }
};

struct AnimationStart {
    uint32_t sequence, key;
    float rate;
};

// 24f3e0 / 306e90 / 437108. The current second key starts the new
// transition. Publish the rate before the optional first step.
template <class G, class Advance>
inline AnimationStart moby_anim_rec_start(Moby<G> m, AnimationRecord r, uint32_t set, uint32_t key,
                                           int32_t duration, bool step, Advance advance) {
    const Animation<G> a(m);
    const float rate = math::fpu::div(1.0f, math::fpu::from_int(duration));
    const uint32_t previous = a.sequence(1);
    r.sequence(0) = previous;
    const uint32_t last = a.key(1);
    r.sequence(1) = set;
    r.key(0) = last;
    r.key(1) = key;
    r.rate() = rate;
    r.time() = 0.0f;
    r.speed() = 1.0f;
    const AnimationStart start{previous, last, rate};
    if (step) advance(r, start);
    return start;
}

}  // namespace RAC_PS2_NS::moby
