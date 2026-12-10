// rac/core/views.h: the indices every per-player or per-view contract takes from its first version (docs/DESIGN.md 12.3,
// docs/online.md section 4). Three separate indices:
//   PlayerId  who is in the game (local, later remote): 0 .. kMaxPlayers - 1
//   ViewId    what is drawn at once (a split screen's part): 0 .. kMaxViews - 1; a local player has one, a remote one none
//   PadSlot   an input device; a local player has one
// The counts are the description's (RAC_GAME_MAX_VIEWS, RAC_GAME_MAX_PLAYERS; unset: 1 view, as many players as views); a game
// unit gets them from its own description, the engine's .cpp files from rac/core/game.h. This header carries no count, so a
// game's units may include it.
#pragma once

#include <array>
#include <cstdint>

namespace rac {

using PlayerId = std::uint8_t;
using ViewId = std::uint8_t;
using PadSlot = std::uint8_t;

// One T per view (the camera's state, a view's passes): with one view, the one T as before
template <typename T, int MaxViews>
using PerView = std::array<T, MaxViews>;

}  // namespace rac
