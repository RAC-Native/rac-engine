#pragma once
#include <rac/moby/animation.h>

namespace RAC_PS2_NS::moby {

struct AnimationTime {
    enum class Step { Exact, SequenceChange, Wrap, Blend };
    float value;
    int16_t last_sample;
    Step step;
};

// 24edc8 / 306448. The key time is signed, in sixteenths. On a
// sequence change or wrap, elapsed time is added after scaling.
template <class G> inline AnimationTime moby_anim_time(Moby<G> m) {
    using Step = AnimationTime::Step;
    const Animation<G> a(m);
    const float t = a.elapsed();
    const auto sample = [&](unsigned i) { return ee_read<int16_t>(a.frame(i) + 4); };
    const auto current = sample(a.sequence(0) == 0xff ? 1 : 0);
    constexpr float scale = 0.0625f;
    if (t == 0.f) return {current * scale, current, Step::Exact};
    if (a.sequence(0) != a.sequence(1)) return {current * scale + t, current, Step::SequenceChange};
    if (a.key(1) < a.key(0)) return {current * scale + t, current, Step::Wrap};
    const auto next = sample(1);
    const float first = current * (1.f - t);
    const float second = next * t;
    return {(first + second) * scale, next, Step::Blend};
}

}  // namespace RAC_PS2_NS::moby
