// The other games' save folders (earlier_saves.h).
#include <rac/games/earlier_saves.h>

#include <algorithm>
#include <array>
#include <system_error>

namespace rac::games {

namespace fs = std::filesystem;

namespace {

struct Named {
    const char* name;
    const char* region;
};
// A game's save folders by its discs: the console's letter ("BA", "BE", "BI"), the disc's serial, the game's own word
constexpr std::array<std::array<Named, 4>, 4> kNames = {{
    {{{"BASCUS-97199RATCHET", "NTSC-U"}, {"BESCES-50916RATCHET", "PAL"}, {"BISCPS-15037RATCHET", "NTSC-J"}}},
    {{{"BASCUS-97268RATCHET", "NTSC-U"}, {"BESCES-51607RATCHET", "PAL"}, {"BISCPS-15056RATCHET", "NTSC-J"}, {"BASCKA-20011RATCHET", "NTSC-K"}}},
    {{{"BASCUS-97353RATCHET", "NTSC-U"}, {"BESCES-52456RATCHET", "PAL"}}},
    {{{"BASCUS-97465RATCHET", "NTSC-U"}, {"BESCES-53285RATCHET", "PAL"}}},
}};

void add(Game g, const fs::path& card, std::vector<SaveFolder>& out) {
    for (const Named& n : kNames[static_cast<std::size_t>(g) - 1]) {
        if (n.name == nullptr || std::any_of(out.begin(), out.end(), [&](const SaveFolder& s) { return s.name == n.name; })) continue;
        std::error_code ec;
        if (fs::path d = card / n.name; fs::is_directory(d, ec)) out.push_back({std::move(d), n.name, n.region});
    }
}

}  // namespace

std::vector<SaveFolder> save_folders(Game g, const Places& p) {
    std::vector<SaveFolder> out;
    for (const fs::path& card : card_places(g, p)) add(g, card, out);
    return out;
}

std::vector<SaveFolder> save_folders_in(Game g, const fs::path& given) {
    std::vector<SaveFolder> out;
    if (given.empty()) return out;
    for (const fs::path& card : {given, given / "memcard", given / "mc0", given / "saves" / "mc0", given / "saves"}) add(g, card, out);
    if (out.empty())  // (the save folder itself)
        for (const Named& n : kNames[static_cast<std::size_t>(g) - 1])
            if (n.name != nullptr && given.filename() == n.name) add(g, given.parent_path(), out);
    return out;
}

}  // namespace rac::games
