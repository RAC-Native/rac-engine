#pragma once
// rac/net/coop.h - co-op's players (docs/online.md 9.22 step C1, 9.23): who plays from which slot, who is present, who is
// down and for how long. Pure state, no session: the game reads it from Lockstep's records each tick, the same on every
// machine. Made from rac1's net_play / players (2026-12-11), its formulas unchanged.
//
//   CoopSlots: slot s of the lockstep stream plays player s + 1 (players count from 1), except that a lead slot L (free
//     mode's room hosted by a guest: the room's host plays player 1) trades places with slot 0: slot L plays player 1 and
//     slot 0 plays player L + 1. Lead 0 is the plain table.
//   CoopCountdown: synced co-op's death countdown (Deadlocked's: a lost player stays down for `frames` game frames, then
//     is put back beside a living one; everyone down restarts the level, the game's). It keeps when each player went down
//     and answers how long is left; what "down", "beside" and "restart" mean is the game's.
#include <cstdint>

#include <rac/core/views.h>

namespace rac::net {

inline constexpr int kCoopMaxPlayers = 8;

// co-op's players count from 1, the engine's PlayerId from 0 (rac/core/players.h): player n is PlayerId n - 1
constexpr ::rac::PlayerId coop_player_id(int player) { return static_cast<::rac::PlayerId>(player - 1); }
constexpr int coop_player_of(::rac::PlayerId p) { return static_cast<int>(::rac::index(p)) + 1; }

struct CoopSlots {
    uint8_t lead = 0;

    int player_of(uint8_t slot) const { return slot == lead ? 1 : slot == 0 ? lead + 1 : slot + 1; }
    uint8_t slot_of(int player) const {
        return player == 1 ? lead : player == lead + 1 ? 0 : static_cast<uint8_t>(player - 1);
    }
};

class CoopCountdown {
public:
    void set_frames(uint64_t frames) { frames_ = frames; }
    uint64_t frames() const { return frames_; }
    bool on() const { return frames_ != 0; }

    // player (1..kCoopMaxPlayers) down at frame `now`, if not down already; false when it was
    bool mark(int player, uint64_t now) {
        if (!valid(player) || down_[player]) return false;
        down_[player] = true;
        at_[player] = now;
        return true;
    }
    void clear(int player) {
        if (valid(player)) down_[player] = false;
    }
    void clear_all() {
        for (bool& d : down_) d = false;
    }
    bool down(int player) const { return valid(player) && down_[player]; }
    uint64_t down_at(int player) const { return down(player) ? at_[player] : 0; }
    // frames left of player's countdown at `now`: -1 not down (or the countdown off), 0 due
    int left(int player, uint64_t now) const {
        if (!on() || !down(player)) return -1;
        const uint64_t since = now - at_[player];
        return since >= frames_ ? 0 : static_cast<int>(frames_ - since);
    }
    bool due(int player, uint64_t now) const { return left(player, now) == 0; }

private:
    static bool valid(int player) { return player >= 1 && player <= kCoopMaxPlayers; }
    uint64_t frames_ = 0;
    bool down_[kCoopMaxPlayers + 1] = {};
    uint64_t at_[kCoopMaxPlayers + 1] = {};
};

}  // namespace rac::net
