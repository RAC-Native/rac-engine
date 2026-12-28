// tests/games/earlier_saves_test.cpp: the earlier games' save folders (earlier_saves.h) among cards made here.
// earlier_saves_test <scratch dir>, or with "--look <game> <folder>" what it finds in a folder
#include <rac/games/earlier_saves.h>

#include <cstdint>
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
using Bytes = std::vector<std::uint8_t>;
void put(Bytes& b, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
void put_at(Bytes& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = static_cast<std::uint8_t>(v >> (8 * i));
}
std::uint32_t checksum(const Bytes& b, std::size_t at, std::size_t n) {  // (the games': written again here, from their description)
    std::uint32_t c = 0xedb88320u;
    for (std::size_t i = at; i < at + n; ++i) {
        c ^= std::uint32_t{b[i]} << 8;
        for (int k = 0; k < 8; ++k) c = (c << 1) ^ ((c & 0x8000u) != 0 ? 0x1f45u : 0u);
    }
    return c & 0xffffu;
}
// A save with nothing of a real one: a record of the items owned (id 10) with `item` in it, and one of an odd size
Bytes made_save(std::size_t item, std::size_t size = 59912) {
    Bytes b;
    put(b, 0x100), put(b, 0xaa4), put(b, 0), put(b, 0);
    put(b, 3), put(b, 5), b.insert(b.end(), 8, 0x5a);
    put(b, 10), put(b, 0x40), b.insert(b.end(), 0x40, 0);
    b[b.size() - 0x40 + item] = 1;
    put(b, 0xffffffffu), put(b, 0);
    const std::size_t length = b.size() - 16;
    put_at(b, 8, static_cast<std::uint32_t>(length));
    put_at(b, 12, checksum(b, 16, length));
    b.resize(size);
    return b;
}
void write(const fs::path& path, const Bytes& b) {
    std::ofstream(path, std::ios::binary | std::ios::trunc).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}
fs::path save(const fs::path& folder) {
    fs::create_directories(folder);
    write(folder / "save0.bin", made_save(0x0a));
    return folder;
}
bool is(const std::vector<games::SaveFolder>& s, std::size_t i, const fs::path& path, const char* name, const char* region) {
    return i < s.size() && s[i].path == path && s[i].name == name && s[i].region == region;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    if (std::string(argv[1]) == "--look" && argc == 4) {
        const auto game = games::from_id(argv[2]);
        const auto found = game ? games::save_folders_in(*game, argv[3]) : std::vector<games::SaveFolder>{};
        for (const auto& f : found)
            for (const auto& [name, data] : games::card_files(f)) std::printf("%s %s %s\n", f.name.c_str(), name.c_str(), games::sound_save(data) ? "whole" : "blank");
        return found.empty() ? 1 : 0;
    }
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
    fs::create_directories(card2 / "BASCUS-97268RATCHET");
    std::ofstream(card2 / "BASCUS-97268RATCHET" / "save0.bin") << "damaged";
    s = games::save_folders(Game::kRac2, p);
    check(s.size() == 2 && s[0].path == old / "BASCUS-97268RATCHET", "a likelier card with nothing whole does not hide an older one");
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

    // the files: a folder as its game leaves it, then with everything that can be wrong with one
    const games::SaveFolder folder{save(top / "files"), "BASCUS-97199RATCHET", "NTSC-U"};
    std::ofstream(folder.path / "save0.bin", std::ios::trunc) << "not a save";
    check(games::card_files(folder).empty(), "no whole save: nothing to show");
    const Bytes good = made_save(0x0a), blank(games::kBlank, 0);
    check(games::sound_save(good) && !games::sound_save(blank) && !games::sound_save({}), "a whole save, a blank one, an empty one");
    write(folder.path / "save4.bin", good);
    write(folder.path / "save1.bin", {});
    write(folder.path / "save2.bin", made_save(0x0a, 0x27ff));
    Bytes bad = good;
    bad[0x30] ^= 1;
    write(folder.path / "save3.bin", bad);
    auto files = games::card_files(folder);
    check(files.size() == 5 && files[0].first == "save0.bin" && files[4].first == "save4.bin" && files[4].second == good, "a whole one behind damaged ones");
    check(files.size() == 5 && files[0].second == blank && files[1].second == blank && files[2].second == blank && files[3].second == blank,
          "text, empty, cut short, changed: blank");
    fs::remove(folder.path / "save0.bin");
    check(games::card_files(folder).size() == 5, "a missing first save does not hide the others");
    for (const std::uint32_t length : {0u, 4u, 0x27f1u, 0x7fffffffu, 0xffffffffu}) {
        bad = good;
        put_at(bad, 8, length);
        if (length < 0x2000) put_at(bad, 12, checksum(bad, 16, length));
        check(!games::sound_save(bad), "a length that is not one");
    }
    bad = good;
    put_at(bad, 20, 0xfffffff0u);  // (the first record's size; the checksum right)
    put_at(bad, 12, checksum(bad, 16, bad[8]));
    check(!games::sound_save(bad), "a record longer than its block");
    std::error_code kept;
    check(fs::file_size(folder.path / "save1.bin", kept) == 0 && !fs::exists(folder.path / "save0.bin"), "the folder left as it was");
    std::printf("[saves] %s\n", g_failed == 0 ? "passed" : "FAILED");
    return g_failed == 0 ? 0 : 1;
}
