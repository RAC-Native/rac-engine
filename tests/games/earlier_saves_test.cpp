// tests/games/earlier_saves_test.cpp: the earlier games' save folders (earlier_saves.h) among cards made here. earlier_saves_test <scratch dir>
#include <rac/games/earlier_saves.h>

#include <cstdio>
#include <fstream>
#include <map>

namespace fs = std::filesystem;
namespace games = rac::games;
using games::Game;

namespace {
int g_failed = 0;
void check(bool ok, const char* what) {
    std::printf("[saves] %s: %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++g_failed;
}
std::map<std::string, fs::path> g_variables;
std::optional<fs::path> variable(const char* name) {
    const auto it = g_variables.find(name);
    return it == g_variables.end() ? std::nullopt : std::optional(it->second);
}
fs::path save(const fs::path& folder) {
    fs::create_directories(folder);
    std::ofstream(folder / "save0.bin", std::ios::binary) << "a save";
    return folder;
}
bool is(const std::vector<games::SaveFolder>& s, std::size_t i, const fs::path& path, const char* name, const char* region) {
    return i < s.size() && s[i].path == path && s[i].name == name && s[i].region == region;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const fs::path top = fs::absolute(argv[1]) / fs::path(u8"Società");
    std::error_code ec;
    fs::remove_all(top, ec);
    games::Places p;
    p.home = top / "home";
    p.config = top / "config";
    p.data = top / "data";
    p.working = top / "played";
    p.variable = &variable;
    fs::create_directories(p.working);
    const fs::path card1 = p.data / "rac1-native" / "memcard", card2 = p.data / "rac2-native" / "memcard";

    check(games::save_folders(Game::kRac1, p).empty(), "a player without the earlier game");
    fs::create_directories(card1 / "BASCUS-00000OTHER");
    std::ofstream(card1 / "BESCES-50916RATCHET") << "a file with the folder's name";
    check(games::save_folders(Game::kRac1, p).empty(), "a card without its saves");
    fs::remove(card1 / "BESCES-50916RATCHET");

    const fs::path pal = save(card1 / "BESCES-50916RATCHET");
    auto s = games::save_folders(Game::kRac1, p);
    check(s.size() == 1 && is(s, 0, pal, "BESCES-50916RATCHET", "PAL"), "a European disc's");
    const fs::path ntsc = save(card1 / "BASCUS-97199RATCHET");
    s = games::save_folders(Game::kRac1, p);
    check(s.size() == 2 && is(s, 0, ntsc, "BASCUS-97199RATCHET", "NTSC-U") && is(s, 1, pal, "BESCES-50916RATCHET", "PAL"), "two discs', both");
    check(games::save_folders(Game::kRac2, p).empty(), "another game's are not taken for it");

    const fs::path old = p.working / "saves" / "mc0";
    const fs::path old_pal = save(old / "BESCES-51607RATCHET");
    save(old / "BASCUS-97268RATCHET");
    const fs::path now = save(card2 / "BASCUS-97268RATCHET");
    s = games::save_folders(Game::kRac2, p);
    check(s.size() == 2 && s[0].path == now && s[1].path == old_pal, "a region from the likeliest card that has it");

    g_variables["RAC1_MEMCARD_DIR"] = top / "copy";
    check(games::save_folders(Game::kRac1, p).empty(), "a test's own card, empty: the player's is not looked at");
    const fs::path copy = save(top / "copy" / "BASCUS-97199RATCHET");
    s = games::save_folders(Game::kRac1, p);
    check(s.size() == 1 && s[0].path == copy, "a test's own card");
    g_variables["RAC1_MEMCARD_DIR"] = "none";
    check(games::save_folders(Game::kRac1, p).empty(), "no card, asked for");
    g_variables.clear();

    for (const fs::path& given : {card1, p.data / "rac1-native", ntsc}) {
        s = games::save_folders_in(Game::kRac1, given);
        check(!s.empty() && s[0].path == ntsc, "a folder the player named");
    }
    check(games::save_folders_in(Game::kRac2, p.working).size() == 2, "an installation the player named");
    check(games::save_folders_in(Game::kRac1, top / "gone").empty() && games::save_folders_in(Game::kRac1, {}).empty(), "a named folder that is not there");
    std::printf("[saves] %s\n", g_failed == 0 ? "passed" : "FAILED");
    return g_failed == 0 ? 0 : 1;
}
