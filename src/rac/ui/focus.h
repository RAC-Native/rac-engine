#pragma once
// rac/ui/focus.h — Pause on Focus Loss ("Pausa senza focus"): the game holds still while its window does not have the focus.
// An option of each game's, Off by default (Daino, 2026-12-20: on, it gets in the way; kept for whoever wants it).
//
// The hold starts only once the window has had the focus: on Wayland a window is shown with its first picture, and GNOME does
// not always give the focus to a game started from a script, so a game held before its first focus never showed (RAC3,
// 2026-12-20). No window library here: the host gives the window's focus each turn of its loop and holds the game when told.

#include <cstdint>

namespace rac::ui {

class FocusHold {
public:
    // One turn of the host's loop: `on` the player's option, `focused` the window's focus now. True: hold the game this turn.
    bool step(bool on, bool focused) {
        if (focused) seen_ = true;
        const bool held = on && seen_ && !focused;
        changed_ = held != held_;
        if (held && !held_) turns_ = 0;
        if (held) ++turns_;
        held_ = held;
        return held;
    }
    bool held() const { return held_; }
    bool changed() const { return changed_; }  // (the last step started or ended a hold)
    uint64_t turns() const { return turns_; }  // the turns of the current hold, or of the last one once it ended

private:
    bool seen_ = false, held_ = false, changed_ = false;
    uint64_t turns_ = 0;
};

}  // namespace rac::ui
