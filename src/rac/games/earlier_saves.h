#pragma once
// rac/games/earlier_saves.h - the saves of the player's other games that a game rewards (docs/other-games.md, "The earlier games' saves").
// On a PS2 they are on the same memory card, each game's in a folder named after its disc. Here each game keeps a card of its own:
// this finds the other games' folders, and the game shows them on its card, read only (rac/ps2/memcard.h, mc_card_show_files).
//
//   for (const games::SaveFolder& s : games::save_folders(games::Game::kRac1)) mc_card_show_files(s.name, games::card_files(s));
//
// What a save is worth is the game's own code's business; here only whether it is whole (sound_save). Everything only reads.
#include <rac/games/installed.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace rac::games {

struct SaveFolder {
    std::filesystem::path path;
    std::string name;    // on the card: "BASCUS-97199RATCHET"
    std::string region;  // "NTSC-U", "PAL", "NTSC-J", "NTSC-K"
};
// `g`'s save folders on this computer, one a region (a player may have two discs): each from the first of card_places() that has one with a whole save in it.
// Empty when there is none, which is no error.
std::vector<SaveFolder> save_folders(Game g, const Places& p = Places::here());
// The same in a folder the player named: a card's folder, a game's data folder or installation, or a save folder itself.
std::vector<SaveFolder> save_folders_in(Game g, const std::filesystem::path& given);

// The folder's saves as the later game's card shows them: "save0.bin" to "save4.bin", always the five, one that is missing, cannot be
// read or is damaged as kBlank zeros. Empty when not one is whole. The later games read the five in turn, and a file they cannot open
// or that is short makes them leave the folder, its other saves unread (a short one stays open too); a blank one only fails its
// checksum, and they go on with the next.
std::vector<std::pair<std::string, std::vector<std::uint8_t>>> card_files(const SaveFolder& folder);
inline constexpr std::size_t kBlank = 0x2800;  // (what the later games read of a save)

// Whether a save's game block is whole, by the rules the four games share: its length, its checksum, its records. The later games check
// the checksum alone, over a length they take from the file.
bool sound_save(const std::vector<std::uint8_t>& file);

}  // namespace rac::games
