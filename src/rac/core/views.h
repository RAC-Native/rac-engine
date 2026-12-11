// rac/core/views.h: the indices every per-player or per-view contract takes from its first version (docs/DESIGN.md 12.3,
// docs/online.md section 4; on branch net, docs/online-n0.md section 1). Three distinct types, so that a pad slot passed
// where a player is meant does not compile; they cost nothing at run time:
//   PlayerId  a player in the game, local or remote (offline: the local players 0 .. n - 1): 0 .. kMaxPlayers - 1
//   ViewId    a view the sim keeps (a camera, its work blocks): 0 .. kMaxViews - 1; view v is player v's, and which views
//             this machine draws, and where (a split screen's rectangles), is presentation, not the sim's
//   PadSlot   a device on this machine
// The counts are the description's (RAC_GAME_MAX_VIEWS, RAC_GAME_MAX_PLAYERS; unset: 1 view, as many players as views); a game
// unit has them from its own description, the engine's .cpp files from rac/core/game.h. This header carries no count, so a
// game's units may include it.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace rac {

enum class PlayerId : std::uint8_t {};
enum class ViewId : std::uint8_t {};
enum class PadSlot : std::uint8_t {};

constexpr std::size_t index(PlayerId p) { return static_cast<std::size_t>(p); }
constexpr std::size_t index(ViewId v) { return static_cast<std::size_t>(v); }
constexpr std::size_t index(PadSlot s) { return static_cast<std::size_t>(s); }
constexpr PlayerId player_of(ViewId v) { return static_cast<PlayerId>(v); }  // (view v is player v's)

// One T per view (the camera's state, a view's passes), indexed by ViewId only: with one view, the one T as before
template <typename T, std::size_t MaxViews>
struct PerView {
    std::array<T, MaxViews> v{};
    constexpr T& operator[](ViewId i) { return v[index(i)]; }
    constexpr const T& operator[](ViewId i) const { return v[index(i)]; }
    static constexpr std::size_t size() { return MaxViews; }
};

}  // namespace rac
