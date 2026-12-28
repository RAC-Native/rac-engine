// rac/scene/own_shadows.h: when a game's own shadows give way to the sun's (rac/look/cascades.h's maps).
#pragma once

#include <atomic>

namespace rac::scene {

// The shadows a game drew before the sun's: hidden while the sun's are drawn, so that there are never two and never none. Nothing here
// depends on which option was changed or in what order: the drawing says it with every frame, and when it stops (no sun where the hero is, the
// option off, another renderer) the game's are back by themselves
class OwnShadows {
public:
    // `passes`: how many of the game's passes a frame's word holds for: the frames on their way between the two threads, times the
    // passes a frame has, and a few more
    explicit constexpr OwnShadows(int passes = 8) : passes_(passes) {}
    // The drawing's, for every frame: whether the sun's shadows are in it
    void drawn(bool shadows) { left_.store(shadows ? passes_ : 0, std::memory_order_relaxed); }
    // The game's, once in every pass of its own shadows: true, they are not to be drawn
    bool hidden() {
        int left = left_.load(std::memory_order_relaxed);
        while (left > 0)
            if (left_.compare_exchange_weak(left, left - 1, std::memory_order_relaxed)) return true;
        return false;
    }

private:
    const int passes_;
    std::atomic<int> left_{0};
};

}  // namespace rac::scene
