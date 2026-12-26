// rac/level/gc_casters.h: the mobys the view does not take, for the sun's maps (casters.h), from the records RAC2, RAC3 and Deadlocked keep.
// The game poses only what it draws: here each moby keeps the pose it was last drawn with, and one never drawn takes another's of its class.
// The game's thread's; the memory is only read.
#pragma once

#include <rac/level/casters.h>

#include <cstdint>
#include <memory>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rac::level {

// What differs between the games, and what a game may choose
struct MobyRules {
    MobyLayout layout;
    std::uint8_t least_fade = 0x60;  // +0x23: under it the alpha test keeps nothing of a moby
    float reach = 400.0f;            // from the eye, how far what casts is looked for (look::CascadeOptions::reach)
    bool clipped = true;             // the game's own draws, which cast too, lack what its clipping cut off: a moby across the view's edge is put here
    bool all = false;                // (testing) those the game drew too
    // A moby may wear another class's model (RAC3's Tyhrranoids): the number the models know class record `cls` (+0x24) by, for a moby whose
    // own number is `own`. Null: its own
    std::uint32_t (*wears)(std::uint32_t cls, std::uint32_t own) = nullptr;
};

class GcMobyCasters {
public:
    // Another level's models (casting_mobys; null: none cast from here): the poses kept are no more
    void load(std::shared_ptr<const MobyModels> models);
    // Before a frame's mobys are drawn; then what the game says of each as it draws it
    void begin();
    void drawn(std::uint32_t moby) {
        if (noting_) drawn_.insert(moby);
    }
    // Its pose: 16 floats a joint, as moby_object's. `cls`: its class's address (+0x24)
    void posed(std::uint32_t moby, std::uint32_t cls, std::span<const float> joints);
    // After them: the others, into `out`. `first`: the address of the first moby's record (0x100 bytes each, up to one of state -1)
    void put(std::span<const std::uint8_t> memory, std::uint32_t first, const scene::View& v, const MobyRules& rules, CastFrame& out);
    bool noting() const { return noting_; }

private:
    struct Pose {
        std::uint32_t cls = 0;
        std::vector<float> joints;
    };
    const Pose* pose_of(std::uint32_t moby, std::uint32_t cls) const;
    std::shared_ptr<const MobyModels> models_;
    bool noting_ = false;
    std::unordered_set<std::uint32_t> drawn_;             // this frame's
    std::unordered_map<std::uint32_t, Pose> poses_;       // by moby, the last it was drawn with
    std::unordered_map<std::uint32_t, std::uint32_t> last_;  // by class, a moby that has one
};

}  // namespace rac::level
