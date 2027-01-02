#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <rac/anim/pose.h>
#include <rac/motion/clock.h>
#include <vector>

namespace rac::motion {
// The game selects the clip, the two current keys and (when available)
// the next descriptor in anim::job format. No source pointers survive take.
struct PoseInput : Clock {
    float recorded = -1; // nonnegative for a known phase increment
    bool encoded = false, overrides_only = false;
    uint32_t id = 0;
    bool observed = false; // infer phase from matching keys
    uint8_t first = 0, second = 0, clip = 0;
    uint16_t flags = 0; // flags after crossing
};

class Poses {
    struct Saved : PoseInput {
        uint32_t start, extra = 0;
    };
    struct Edit {
        uint32_t at;
        float original;
    };
    std::vector<uint8_t> bytes, history;
    std::vector<Saved> jobs, previous;
    std::vector<Edit> edits;
    template <class T> T get(uint32_t p) const;
    template <class T> T prior(uint32_t p) const;
    template <class T> void put(uint32_t p, T v);
    void change(uint32_t at, float value);
    void overrides(uint32_t job, uint32_t old, float fraction);
    struct Builder;

public:
    using Read = const void* (*)(uint32_t offset, uint32_t size); // null for invalid ranges
    using Matrix = RAC_PS2_NS::math::Mat4;
    using Key = std::array<uint8_t, 16>;
    // Start a new step. Index 0 means hold. Only take calls the game reader.
    void reset();
    size_t size_bytes() const;
    uint32_t take(const PoseInput& input, const void* job, uint32_t count, const Key* neighbour, Read read);
    int evaluate(uint32_t index, Matrix* out) const;
    // On the EE rounding thread. out has room for the captured joint count.
    // On a hold it retains the caller's original matrices.
    const char* carry(uint32_t index, uint32_t last, bool stopped, float fraction, Matrix* out, int& count);
};
} // namespace rac::motion
