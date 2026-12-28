// tests/games/installed_test.cpp: rac::games (installed.h) in a player's folder made here. installed_test <scratch dir>
#include <rac/games/installed.h>
#include <rac/platform/platform.h>

#include "made_disc.h"

#include <cstdio>
#include <fstream>
#include <map>

namespace fs = std::filesystem;
namespace games = rac::games;
using games::From;
using games::Game;

namespace {
int g_failed = 0;
void check(bool ok, const char* what) {
    std::printf("[games] %s: %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++g_failed;
}
std::map<std::string, fs::path> g_variables;
std::optional<fs::path> variable(const char* name) {
    const auto it = g_variables.find(name);
    return it == g_variables.end() || it->second.empty() ? std::nullopt : std::optional(it->second);
}
void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}
std::string utf8(const fs::path& p) {
    const std::u8string s = p.generic_u8string();
    return {s.begin(), s.end()};
}
void launcher_says(const games::Places& p, const std::string& games) {
    write(p.config / "RAC Native Launcher" / "launcher.json", "{\n  \"games\": {" + games + "},\n  \"prefs\": {\"lang\": \"it\", \"uiScale\": 0.5}\n}");
}
std::string entry(const char* game, const fs::path& dir) { return std::string("\"") + game + "\": {\"dir\": \"" + utf8(dir) + "\"}"; }
bool at(const std::optional<games::Installed>& i, const fs::path& folder, From from) { return i && i->folder == folder && i->from == from; }
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const fs::path top = fs::absolute(argv[1]) / fs::path(u8"Società");  // (an accent on the way to everything)
    std::error_code ec;
    fs::remove_all(top, ec);
    games::Places p;
    p.home = top / "home";
    p.config = top / "config";
    p.data = top / "data";
    p.working = top / "played" / "rac3-native" / "build";
    p.variable = &variable;
    fs::create_directories(p.working);

    {  // the names
        bool all = true;
        for (Game g : games::kGames) all = all && games::from_id(games::id(g)) == g;
        check(all && games::from_id("deadlocked") == Game::kDeadlocked && !games::from_id("rac5") && !games::from_id(""), "the games by their ids");
    }
    {  // nothing at all
        bool none = true;
        for (Game g : games::kGames) none = none && !games::installed(g, p) && games::discs(g, p).empty();
        check(none, "a player with no other game");
        check(!games::installed(Game::kRac1, games::Places{}) && games::card_places(Game::kRac2, games::Places{}).empty(), "a computer that names no folder");
    }

    const fs::path standard = p.home / "RAC-Native" / "rac2-native", beside = top / "played" / "rac2-native-game", listed = top / "Giochi" / fs::path(u8"R&C 2 è qui");
    fs::create_directories(standard);
    check(!games::installed(Game::kRac2, p), "a folder its setup has not run in");
    fs::create_directories(standard / "assets");
    check(at(games::installed(Game::kRac2, p), standard, From::kDefault), "where the launcher installs");
    fs::create_directories(beside / "assets");
    check(at(games::installed(Game::kRac2, p), beside, From::kBeside), "beside the game that asks");
    fs::create_directories(listed / "assets");
    launcher_says(p, entry("rac2", listed) + ", " + entry("deadlocked", listed) + ", \"rac1\": {\"settings\": {}}");
    check(at(games::installed(Game::kRac2, p), listed, From::kLauncher) && games::installed(Game::kDeadlocked, p), "in the launcher's list, a name with an accent");
    check(!games::installed(Game::kRac1, p), "in the list without a folder");
    launcher_says(p, entry("rac2", top / "gone"));
    check(at(games::installed(Game::kRac2, p), beside, From::kBeside), "the list's folder gone: the next place");
    for (const char* bad : {"", "{", "[1, 2]", "{\"games\": 3}", "{\"games\": {\"rac2\": {\"dir\": 7}}}", "\xff\xfe\x00"}) {
        write(p.config / "RAC Native Launcher" / "launcher.json", bad);
        if (!at(games::installed(Game::kRac2, p), beside, From::kBeside)) check(false, "a damaged list");
    }
    write(p.config / "RAC Native Launcher" / "launcher.json", "\xef\xbb\xbf{\"games\": {" + entry("rac2", listed) + "}}");
    check(at(games::installed(Game::kRac2, p), listed, From::kLauncher), "damaged lists passed over, a byte order mark read past");
    g_variables["LAUNCHER_USER_DATA"] = top / "elsewhere";
    check(at(games::installed(Game::kRac2, p), beside, From::kBeside), "the launcher's own folder moved by its variable");
    g_variables.clear();
    g_variables["RAC2_GAME_DIR"] = standard;
    check(at(games::installed(Game::kRac2, p), standard, From::kGiven), "given by the variable, before the list");
    g_variables["RAC2_GAME_DIR"] = top / "gone";
    check(!games::installed(Game::kRac2, p), "given wrong: no other place is looked at");
    g_variables["RAC2_GAME_DIR"] = "none";
    check(!games::installed(Game::kRac2, p), "given as none");
    g_variables.clear();

    // the discs
    const fs::path images = top / "dischi", ntsc = images / "gc.iso", pal = images / fs::path(u8"gc è pal.iso"), other = images / "rac1.iso", odd = images / "prototype.iso";
    made::Disc("SCUS_972.68", "1.01").save(ntsc);
    made::Disc("SCES_516.07", "1.00").save(pal);
    made::Disc("SCUS_971.99", "1.00").save(other);
    made::Disc("SCPS_000.00", "0.10").save(odd);
    write(images / "text.iso", "not a disc");
    write(listed / "assets" / "iso-path.txt", utf8(ntsc) + "  \r\n");
    write(listed / "assets" / "data-discs.txt", utf8(pal) + "\n" + utf8(ntsc) + "\n\n" + utf8(other) + "\n" + utf8(images / "gone.iso") + "\n" + utf8(images / "text.iso") + "\n" + utf8(odd));
    std::vector<games::Disc> d = games::discs(Game::kRac2, p);
    check(d.size() == 3 && d[0].image == ntsc && d[0].boot == "SCUS_972.68" && d[0].version == "1.01" && d[0].region == "NTSC-U", "the disc it plays from first");
    check(d.size() == 3 && d[1].image == pal && d[1].region == "PAL" && d[2].boot == "SCPS_000.00" && d[2].region.empty(),
          "then its other discs: once each, none of another game's, none gone or unreadable");
    fs::create_directories(listed / "assets" / "iso");
    fs::create_symlink(ntsc, listed / "assets" / "iso" / "rac2-ntsc-u.iso", ec);
    if (!ec) check(games::discs(Game::kRac2, p).size() == 3, "the setup's link to the same image is not another disc");
    fs::remove(ntsc);
    d = games::discs(Game::kRac2, p);
    check(d.size() == 2 && d[0].image == pal, "an image moved away (its link left behind) is passed over");
    g_variables["RAC2_ISO"] = odd;
    d = games::discs(Game::kRac2, p);
    check(d.size() == 1 && d[0].image == odd, "an image given by the variable, alone");
    g_variables["RAC2_ISO"] = "none";
    check(games::discs(Game::kRac2, p).empty(), "none given");
    g_variables.clear();

    // the memory cards
    const auto cards = [&](Game g) { return games::card_places(g, p); };
    check(cards(Game::kRac1) == std::vector<fs::path>{p.data / "rac1-native" / "memcard"}, "a card, its game not installed");
    check(cards(Game::kRac2) == std::vector<fs::path>{p.data / "rac2-native" / "memcard", listed / "saves" / "mc0", listed / "build" / "saves" / "mc0", p.working / "saves" / "mc0"},
          "RAC2's, and where its first releases kept it");
    g_variables["RAC2_MEMCARD_DIR"] = top / "card";
    check(cards(Game::kRac2) == std::vector<fs::path>{top / "card"}, "a card given by the variable, alone");
    g_variables["RAC2_SAVE_DIR"] = top / "old";
    check(cards(Game::kRac2) == std::vector<fs::path>{top / "old" / "mc0"}, "RAC2_SAVE_DIR first, its mc0");
    g_variables["RAC1_MEMCARD_DIR"] = "none";
    check(cards(Game::kRac1).empty(), "a card given as none");
    g_variables.clear();

    {  // this computer, whatever is on it: only that the folders are where the platform says
#if defined(_WIN32)  // (as the system hands it to a program: wide; set_environment's bytes go through the code page)
        _wputenv_s(L"RAC1_MEMCARD_DIR", (top / "card").c_str());
#else
        rac::platform::set_environment("RAC1_MEMCARD_DIR", utf8(top / "card"));
#endif
        const games::Places here = games::Places::here();
        check(here.data / "gamestest" == rac::platform::data_dir() && here.config / "gamestest" == rac::platform::config_dir() && here.working == fs::current_path(), "this computer's folders");
        check(games::card_places(Game::kRac1) == std::vector<fs::path>{top / "card"}, "this computer's variables, an accent in one");
    }
    std::printf("[games] %s\n", g_failed == 0 ? "passed" : "FAILED");
    return g_failed == 0 ? 0 : 1;
}
