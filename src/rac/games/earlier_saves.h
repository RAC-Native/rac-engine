#pragma once
// rac/games/earlier_saves.h - the saves of the player's other games that a game rewards (docs/other-games.md, "The earlier games' saves").
// On a PS2 they are on the same memory card, each game's in a folder named after its disc. Here each game keeps a card of its own:
// this finds the other games' folders, and the game shows them on its card, read only (rac/ps2/memcard.h, mc_card_show_folder).
//
//   for (const games::SaveFolder& s : games::save_folders(games::Game::kRac1)) mc_card_show_folder(s.path.string(), s.name);
//
// What a save is worth is the game's own code's business: nothing here looks into one. Everything only reads.
#include <rac/games/installed.h>

#include <filesystem>
#include <string>
#include <vector>

namespace rac::games {

struct SaveFolder {
    std::filesystem::path path;
    std::string name;    // on the card: "BASCUS-97199RATCHET"
    std::string region;  // "NTSC-U", "PAL", "NTSC-J", "NTSC-K"
};
// `g`'s save folders on this computer, one a region (a player may have two discs): each from the first of card_places() that has it.
// Empty when there is none, which is no error.
std::vector<SaveFolder> save_folders(Game g, const Places& p = Places::here());
// The same in a folder the player named: a card's folder, a game's data folder or installation, or a save folder itself.
std::vector<SaveFolder> save_folders_in(Game g, const std::filesystem::path& given);

}  // namespace rac::games
