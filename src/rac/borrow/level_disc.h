#pragma once
// rac/borrow/level_disc.h - the levels of a disc of any of the four games. The games keep a level's core (its classes and textures,
// rac/formats/level_core.h) in one layout; what differs is how the disc says where it is, and that is all this file knows:
//
//   the first    a table at sector 1500 of the levels' headers, each naming its data file's sectors
//   the second   the files G/LEVEL<n>.WAD
//   the third    a table at sector 1001 of the levels' files
//   Deadlocked   the same at other offsets, its texels in the GS's block order
//
// A damaged disc is refused with a reason; nothing is read past the image's end.
#include <rac/formats/level_core.h>
#include <rac/games/installed.h>
#include <rac/io/iso9660.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace rac::borrow {

class LevelDisc {
public:
    bool open(games::Game game, const std::filesystem::path& image, std::string& error);
    bool open(games::Game game, std::span<const std::byte> image, std::string& error);  // (kept by reference)

    games::Game game() const { return game_; }
    std::vector<int> levels() const;  // their numbers, in order
    // Which image this is, in 16 hexadecimal digits: its size, its SYSTEM.CNF and where its levels are. Not its whole content
    const std::string& print() const { return print_; }
    bool read_core(int level, formats::LevelCore& out, std::string& error) const;
    // A level's sounds: its own bank (0), that of one of its three chunks (1 to 3, the second and third games) or of one of its
    // missions (4 and on, Deadlocked), the file as it is on the disc: empty, it has none there. False, with why: it cannot be read
    static constexpr int kChunkBanks = 1, kMissionBanks = 4, kBanks = kMissionBanks + 128;
    bool read_bank(int level, int bank, std::vector<std::uint8_t>& out, std::string& error) const;

private:
    struct Level {
        int number = 0;
        std::uint32_t sector = 0;  // of its header
    };
    bool load(std::string& error);
    bool find_levels(std::string& error);
    bool read_head(int level, std::vector<std::uint8_t>& head, std::uint64_t& base, std::string& error) const;
    bool sectors(std::uint64_t first, std::uint64_t bytes, std::vector<std::uint8_t>& out) const;  // false: not all there

    games::Game game_ = games::Game::kRac1;
    io::IsoImage iso_;
    std::vector<Level> levels_;
    std::string print_;
};

}  // namespace rac::borrow
