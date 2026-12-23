// rac/core/players.h: who the players are this frame, for the engine code that means "the player" (docs/online-n0.md
// section 3a). Header-only and plain data: the game fills it, the engine reads it.
//
//   PlayersT<MaxPlayers, MaxViews>  the sim's players: how many slots, who is present, who is down, each one's team, hero
//                                   pose and camera (view v is player v's, views.h). The same on every machine.
//   LocalPlayers                    which of them this machine plays: presentation only.
//   nearest_present, nearest_local  the present player (any, or this machine's) whose camera is nearest a point: a sound's
//                                   two ears (nearest_view: among any mask).
//
// The rules (online-n0.md 3a):
//   1. Every engine entry point that means "the player" takes `const Players&` (and `LocalPlayers` when it is about what
//      this machine shows or plays) as a parameter. There is no global "the players".
//   2. The game fills it once per frame, after its simulation step, from its own state (rac1: from the players' contexts),
//      before the engine code that reads it. The engine never writes it, and it is never part of the hashed state.
//   3. Code that changes the simulation (moby update centres, anything whose result reaches the sim's memory) reads only what
//      is identical on every machine: the sim's camera state and hero poses, `present` and `down` as the lockstep records
//      give them. Never `LocalPlayers`, never a drawn or interpolated camera. Sound and drawing may use `LocalPlayers`.
//   4. One player (the defaults) is today's behaviour: count 1, player 0 present and local.
// Nothing about a player's turn in a context swap is here: a consumer that needs it takes it as an argument of its call.
#pragma once

#include <rac/core/views.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace rac {

inline constexpr std::size_t kPlayersMaskBits = 32;  // (the masks' width: at most 32 players)

struct HeroPose {
    float pos[3] = {};  // world position
    float facing = 0;   // yaw, radians
};

inline constexpr std::uint8_t kViewUnderwater = 1u << 0;  // CameraPose::flags: the camera is under water (the sound's filter)

struct CameraPose {
    float eye[3] = {};
    float fwd[3] = {0, 0, 1};
    float up[3] = {0, 1, 0};
    float fov = 0;            // vertical, radians; 0 unknown
    std::uint8_t flags = 0;   // kView*
};

template <std::size_t MaxPlayers, std::size_t MaxViews>
struct PlayersT {
    static_assert(MaxPlayers >= 1 && MaxPlayers <= kPlayersMaskBits, "at most 32 players");
    static_assert(MaxViews >= 1 && MaxViews <= MaxPlayers, "a view per player at most");

    std::uint8_t count = 1;         // slots in use, 1 .. MaxPlayers
    std::uint32_t present = 1;      // a bit per PlayerId: in the game now (not dropped out, not an empty slot)
    std::uint32_t down = 0;         // a bit per PlayerId: dead or waiting to come back (net/coop.h's countdown)
    std::array<std::uint8_t, MaxPlayers> team{};  // 0 none (co-op); competitive modes' teams from 1
    std::array<HeroPose, MaxPlayers> hero{};
    PerView<CameraPose, MaxViews> view{};

    static constexpr std::size_t max_players() { return MaxPlayers; }
    static constexpr std::size_t max_views() { return MaxViews; }
    constexpr bool is_present(PlayerId p) const { return index(p) < count && (present >> index(p) & 1u) != 0; }
    constexpr bool is_down(PlayerId p) const { return (down >> index(p) & 1u) != 0; }
};

// This machine's players: a bit per PlayerId played here. Presentation only (rule 3)
struct LocalPlayers {
    std::uint32_t mask = 1;
    constexpr bool has(PlayerId p) const { return (mask >> index(p) & 1u) != 0; }
};

// The present player, among those in `among` (a bit per PlayerId), with a view whose camera eye is nearest `pos` (ties: the
// lower PlayerId, a strict <), and that distance; false when there is none
template <std::size_t P, std::size_t V>
bool nearest_view(const PlayersT<P, V>& ps, std::uint32_t among, const float pos[3], PlayerId* who, float* distance = nullptr) {
    bool found = false;
    float best = 0;
    for (std::size_t i = 0; i < V; ++i) {
        const auto p = static_cast<PlayerId>(i);
        if ((among >> i & 1u) == 0 || !ps.is_present(p)) continue;
        const CameraPose& c = ps.view[static_cast<ViewId>(i)];
        const float dx = c.eye[0] - pos[0], dy = c.eye[1] - pos[1], dz = c.eye[2] - pos[2];
        const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!found || d < best) found = true, best = d, *who = p;
    }
    if (found && distance != nullptr) *distance = best;
    return found;
}

// A sound's two ears (rac1's): the session's, the nearest of all present players, the same on every machine (it may reach
// the sim's or the IOP's state: rule 3 allows it, it reads no LocalPlayers) ...
template <std::size_t P, std::size_t V>
bool nearest_present(const PlayersT<P, V>& ps, const float pos[3], PlayerId* who, float* distance = nullptr) {
    return nearest_view(ps, ps.present, pos, who, distance);
}
// ... and this machine's, the nearest of its own players: presentation only
template <std::size_t P, std::size_t V>
bool nearest_local(const PlayersT<P, V>& ps, LocalPlayers local, const float pos[3], PlayerId* who, float* distance = nullptr) {
    return nearest_view(ps, local.mask, pos, who, distance);
}

}  // namespace rac
