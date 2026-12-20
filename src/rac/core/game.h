// rac/core/game.h: the description's values for the engine's own .cpp files (rac_game_config.h: never a game's units).
#pragma once

#include <rac_game_config.h>
#include <rac/core/players.h>
#include <rac/core/views.h>

namespace rac::game {

inline constexpr int kId = RAC_GAME_ID;            // 1 rac1, 2 rac2, 3 rac3, 4 Deadlocked
inline constexpr int kMaxViews = RAC_GAME_MAX_VIEWS;  // the views the sim keeps (RAC_GAME_MAX_VIEWS; 1 unset)
inline constexpr int kMaxPlayers = RAC_GAME_MAX_PLAYERS;  // the players here (RAC_GAME_MAX_PLAYERS; unset: kMaxViews)
static_assert(kMaxViews >= 1 && kMaxPlayers >= kMaxViews, "the description's views and players");

template <typename T>
using PerView = ::rac::PerView<T, static_cast<std::size_t>(kMaxViews)>;
// this game's players (rac/core/players.h)
using Players = ::rac::PlayersT<static_cast<std::size_t>(kMaxPlayers), static_cast<std::size_t>(kMaxViews)>;

}  // namespace rac::game
