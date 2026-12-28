#pragma once
// rac/control/quick_tap.h — "Tap Triangle": a short press of the quick select's button takes the item used before, a hold
// opens the quick select as always (docs/control-styles.md 4.2). QuickTap is rac1's (src/game/enhance/quick_tap.hpp there):
// the last three items and the short press told from the hold. RingTap is for a game whose quick select opens on the press
// itself (RAC2, RAC3): the game keeps its button and its ring, and a ring that opened and closed on a short press with
// nothing chosen is the tap.

#include <array>
#include <cstdint>

namespace rac::control {

inline constexpr int kTapTicks = 9;  // a press this long (1/60 s) is a hold: rac1's

struct QuickTap {
    enum class Action { kWait, kTap, kHold };

    std::array<uint32_t, 3> recent{};  // the last items in hand, the present one first; 0 none
    uint32_t observed = 0, pending = 0;
    bool triple = false;
    int ticks = 0;

    // The item in hand (0: none, ignored). The one a tap asked for turns the list, so that the next tap goes on to the third;
    // any other goes to its front.
    void observe(uint32_t item) {
        if (item == 0 || item == observed) return;
        observed = item;
        if (item == pending) {
            if (item == recent[2]) recent = {item, recent[0], recent[1]};
            else if (triple && recent[2] != 0) recent = {item, recent[2], recent[0]};
            else recent = {item, recent[0], recent[2]};
        } else {
            recent = {item, recent[0], item == recent[1] ? recent[2] : recent[1]};
        }
        pending = 0;
    }

    // The item a tap takes among the last `slots` (2 or 3): the first that `allowed(item)` still lets the hero have; 0 none
    template <class Allowed>
    uint32_t choose(int slots, Allowed allowed) {
        triple = slots == 3;
        pending = 0;
        for (int i = 1; i < slots && i < 3; ++i)
            if (recent[i] != 0 && allowed(recent[i])) return pending = recent[i];
        return 0;
    }

    // Once a tick with the button's edges: kHold after `threshold` ticks held, kTap when let go before
    Action update(bool press, bool held, bool release, int threshold = kTapTicks) {
        if (press) ticks = 0;
        if (!press && ticks == 0) return Action::kWait;
        if (!held) {
            ticks = 0;
            return release ? Action::kTap : Action::kWait;
        }
        if (++ticks < threshold) return Action::kWait;
        ticks = 0;
        return Action::kHold;
    }
};

class RingTap {
public:
    QuickTap items;

    // Once a tick (1/60 s): the button held, the ring open, something chosen on it, and the item the game was last asked to put
    // in hand (0 none). True once, when a short press opened the ring, the ring has closed and nothing was taken from it. A
    // press that opens no ring (a vendor's, a scene's) is never a tap.
    bool step(bool held, bool open, bool chosen, uint32_t asked) {
        const bool press = held && !was_held_, release = !held && was_held_;
        was_held_ = held;
        if (press) {
            stage_ = Stage::kPressed;
            opened_ = open, chosen_ = false, asked_ = asked, waited_ = 0;
        }
        const QuickTap::Action a = items.update(press, held, release);
        if (stage_ == Stage::kIdle) return false;
        if (a == QuickTap::Action::kHold) stage_ = Stage::kIdle;
        if (a == QuickTap::Action::kTap) stage_ = Stage::kTapped;
        if (open) opened_ = true, chosen_ = chosen;
        if (stage_ != Stage::kTapped) return false;
        if (++waited_ > kMaxWait) stage_ = Stage::kIdle;
        if (open || !opened_ || stage_ == Stage::kIdle) return false;
        stage_ = Stage::kIdle;
        return !chosen_ && (asked == asked_ || asked == 0);
    }

    void reset() { *this = {}; }

private:
    enum class Stage { kIdle, kPressed, kTapped };
    static constexpr int kMaxWait = 60;  // (a ring that opens after the button was let go: a game that pauses first)
    Stage stage_ = Stage::kIdle;
    bool was_held_ = false, opened_ = false, chosen_ = false;
    uint32_t asked_ = 0;
    int waited_ = 0;
};

}  // namespace rac::control
