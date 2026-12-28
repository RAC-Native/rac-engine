#pragma once
// rac/games/installed.h - the other games on this computer: where each one is installed, its disc images, the places its memory
// card may be in (docs/other-games.md). One answer for whatever a game does with another's data: its saves' bonuses, its content.
// Everything here only reads, and a game that is not there is an ordinary answer, never an error.
//
//   if (const auto g = games::installed(games::Game::kRac2)) ...           g->folder, g->from
//   for (const games::Disc& d : games::discs(games::Game::kRac2)) ...      d.image, d.boot ("SCUS_972.68"), d.region
//   for (const auto& dir : games::card_places(games::Game::kRac1)) ...     folders that hold a card's folders, the first one first
//
// It reads files, among them the start of each disc image, which may be on a slow disk: call it as the game starts or from a
// thread of its own, never in a frame.
//
// A game's own variables come first and then alone: with one set, nothing else is looked at, so a test or a development build
// never reaches the player's own files. <P> is RAC1_, RAC2_, RAC3_ or DL_, whichever game is asking:
//   <P>GAME_DIR      the folder the game is installed in     ("none": it is not installed)
//   <P>ISO           its disc image                          ("none": it has none)
//   <P>MEMCARD_DIR   its memory card's folder                ("none": it has none); RAC2_SAVE_DIR before it, the card in its mc0
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rac::games {

enum class Game : std::uint8_t { kRac1 = 1, kRac2, kRac3, kDeadlocked };  // (RAC_GAME_ID's numbers)
inline constexpr Game kGames[] = {Game::kRac1, Game::kRac2, Game::kRac3, Game::kDeadlocked};

const char* id(Game g);       // "rac1" "rac2" "rac3" "dl": in a content's id (docs/modding.md, L3)
const char* title(Game g);    // "Ratchet & Clank", for a message to the player
const char* project(Game g);  // "rac1-native": its folder's name among the player's
std::optional<Game> from_id(std::string_view id);  // the launcher's "deadlocked" too

// Where to look. here(): this computer and this player. A test gives its own, and its own variables.
struct Places {
    std::filesystem::path home;      // the player's folder (~, %USERPROFILE%)
    std::filesystem::path config;    // what holds each program's settings: ~/.config, %APPDATA%, ~/Library/Application Support
    std::filesystem::path data;      // what holds each program's data: ~/.local/share, %APPDATA%, ~/Library/Application Support
    std::filesystem::path working;   // the folder this game is played from (its installation's, or its build's)
    std::optional<std::filesystem::path> (*variable)(const char* name) = nullptr;  // an environment variable; none: not set, or empty
    static Places here();
};

enum class From : std::uint8_t {
    kGiven,     // <P>GAME_DIR
    kLauncher,  // the launcher's list (launcher.json)
    kBeside,    // a folder with the game's name beside this game's
    kDefault,   // ~/RAC-Native/<project>, where the launcher installs
};
struct Installed {
    Game game = Game::kRac1;
    std::filesystem::path folder;
    From from = From::kDefault;
};
// The folder `g` is installed in. A folder that is not there any more, or does not look like the game's, is passed over.
std::optional<Installed> installed(Game g, const Places& p = Places::here());

struct Disc {
    Game game = Game::kRac1;
    std::filesystem::path image;
    std::string boot;     // the file it boots: "SCUS_972.68"
    std::string version;  // SYSTEM.CNF's VER: "1.01"
    std::string region;   // "NTSC-U", "PAL", "NTSC-J", "NTSC-K"; "" for a disc that is not in the list (a demo's, a prototype's)
};
// The disc images `g` was set up with that are still there, the one it plays from first. An image of another of the four games is left out.
std::vector<Disc> discs(Game g, const Places& p = Places::here());

// The folders that may hold `g`'s memory card, each with the card's own folders in it (BASCUS-97199RATCHET), the likeliest first.
// They need not exist, and one may exist without a save: the caller looks for the folder it wants in each. A card outlives its
// game: this answers when `g` is no longer installed too.
std::vector<std::filesystem::path> card_places(Game g, const Places& p = Places::here());

}  // namespace rac::games
