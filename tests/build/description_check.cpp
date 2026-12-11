// tests/build/description_check.cpp: the description as the engine's .cpp files see it (rac_game_config.h through
// rac/core/env.h and rac/core/game.h), checked at compile time for the game tests/build was configured with. Compiled only.
#include <rac/core/env.h>
#include <rac/core/game.h>

#include <type_traits>

namespace {
constexpr bool same(const char* a, const char* b) {
    for (; *a != 0 && *a == *b; ++a, ++b) {}
    return *a == *b;
}
}  // namespace

#if RAC_GAME_ID == 4
static_assert(same(RAC_ENV("JOBS"), "DL_JOBS"), "Deadlocked's variables are DL_* (DESIGN.md 11.4)");
static_assert(same(RAC_GAME_NAME, "deadlocked") && rac::game::kMaxViews == 4 && rac::game::kMaxPlayers == 4, "Deadlocked's description");
#elif RAC_GAME_ID == 3
static_assert(same(RAC_ENV("JOBS"), "RAC3_JOBS"), "rac3's variables are RAC3_*");
#elif RAC_GAME_ID == 2
static_assert(same(RAC_ENV("JOBS"), "RAC2_JOBS"), "rac2's variables are RAC2_*");
#else
static_assert(same(RAC_ENV("JOBS"), "RAC1_JOBS"), "rac1's variables are RAC1_*");
#endif
#if defined(EXPECT_VIEWS)
static_assert(rac::game::kMaxViews == EXPECT_VIEWS && rac::game::kMaxPlayers == EXPECT_PLAYERS, "the views and players given");
#elif RAC_GAME_ID != 4
static_assert(rac::game::kMaxViews == 1 && rac::game::kMaxPlayers == 1, "unset: one view, one player");
#endif
static_assert(sizeof(rac::game::PerView<int>) == sizeof(int) * rac::game::kMaxViews, "one T per view");
// (the three indices are distinct types: a pad slot is not a player, nor a player a view)
static_assert(!std::is_convertible_v<rac::PadSlot, rac::PlayerId> && !std::is_convertible_v<rac::PlayerId, rac::ViewId> &&
                  !std::is_convertible_v<int, rac::ViewId>,
              "PlayerId, ViewId and PadSlot do not convert into one another");
static_assert(rac::index(rac::player_of(rac::ViewId{1})) == 1, "view v is player v's");

int rac_description_check() { return rac::game::kId; }
