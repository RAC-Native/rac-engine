// tests/mods: rac::mods on made-up mods. The page against rac1's own (rac1_reference.h) on random lists and presses; the library's
// manifests, choices and order; the builds over a made-up disc.
#include "rac1_reference.h"

#include <rac/mods/builds.h>
#include <rac/mods/library.h>
#include <rac/mods/installed.h>
#include <rac/mods/menu.h>
#include <rac/platform/platform.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>

namespace fs = std::filesystem;
namespace ref = rac1_reference;
using namespace rac::mods;

namespace {
int g_failed = 0;
#define CHECK(c)                                                             \
    do {                                                                     \
        if (!(c)) {                                                          \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c);       \
            ++g_failed;                                                      \
        }                                                                    \
    } while (0)

void put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
std::string get(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

// ---- the page as rac1 has it ----
class RefSource final : public Source {
public:
    std::vector<ref::ModInfo> mods;
    int count() const override { return static_cast<int>(mods.size()); }
    Item item(int i) const override {
        const ref::ModInfo& m = mods[static_cast<size_t>(i)];
        return {m.folder, m.name, m.author, m.version, m.description, m.error, m.level_wait.empty() ? m.code_wait : m.level_wait, m.code_error,
                m.code, m.enabled, m.active};
    }
    void set_enabled(int i, bool on) override {
        if (mods[static_cast<size_t>(i)].error.empty()) mods[static_cast<size_t>(i)].enabled = on;
    }
};
std::string rac1_safe(std::string_view s) { return ref::font_safe(std::string(s)); }

void same_as_rac1() {
    // the words
    for (int code = 0; code < 7; ++code) {
        ref::g_language = code;
        const Lang lang = lang_of_game(code == 2 ? 0 : code);  // (rac1's French pages are in English)
        for (int w = 0; w < ref::T_COUNT; ++w) CHECK(ascii(word(static_cast<Word>(w), lang)) == ref::texts()[w]);
    }
    std::mt19937 rng(1224);
    auto pick = [&](int n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); };
    auto maybe = [&](const char* s) { return pick(3) == 0 ? std::string(s) : std::string(); };
    int rows = 0;
    for (int round = 0; round < 150; ++round) {
        RefSource s;
        const int n = pick(26);
        for (int i = 0; i < n; ++i) {
            ref::ModInfo m;
            m.folder = "mod" + std::to_string(i);
            m.name = pick(2) ? "Città di notte" : "Night";
            m.author = maybe("Someone");
            m.version = maybe("1.2");
            m.description = maybe("New \"lights\"\n");
            m.error = pick(8) == 0 ? "no mod.json" : "";
            m.level_wait = pick(6) == 0 ? "needs setup (no build)" : "";
            m.code = pick(3) == 0;
            m.code_wait = pick(6) == 0 ? "needs setup (no plugin)" : "";
            m.code_error = pick(6) == 0 ? "it did not start" : "";
            m.enabled = m.error.empty() && pick(2);
            m.active = m.enabled ? m.level_wait.empty() && m.code_wait.empty() && pick(4) : m.error.empty() && pick(4) == 0;
            s.mods.push_back(m);
        }
        ref::g_mods = s.mods;
        ref::g_top = 0, ref::g_confirm = -1, ref::g_prev_sel = 0;
        Menu menu(s, ref::VISIBLE, &rac1_safe);
        int sel = 0;
        for (int press = 0; press < 80; ++press) {
            const int shown = std::min(n, ref::VISIBLE);
            const int what = pick(5);  // up, down, cross, nothing
            const bool up = what == 0, down = what == 1 || what == 4;
            if (up) sel = std::max(0, sel - 1);  // (the game's widget moves first and stops at its ends)
            if (down) sel = std::min(std::max(0, shown - 1), sel + 1);
            CHECK(menu.scroll(up, down, sel) == ref::dpad((up ? 0x1000u : 0) | (down ? 0x4000u : 0), sel));
            if (what == 2) {
                menu.step(menu.top() + sel);
                ref::row_step(ref::g_top + sel);
            }
            CHECK(menu.top() == ref::g_top && menu.state().confirm == ref::g_confirm);
            for (int code : {0, 3, 4, 5}) {
                ref::g_language = code;
                const Lang lang = lang_of_game(code);
                for (int i = -1; i <= ref::VISIBLE; ++i) {
                    CHECK(ascii(menu.value(menu.top() + i, lang)) == ref::row_value(ref::g_top + i));
                    CHECK(ascii(menu.help(menu.top() + i, lang)) == ref::help_text(ref::g_top + i));
                    ++rows;
                }
            }
        }
    }
    std::printf("the page: %d rows as rac1's\n", rows);
}

// ---- the library ----
void library(const fs::path& root) {
    const fs::path mods = root / "mods", prefs = root / "config" / "mods.txt";
    Library none;
    none.find({mods, {}, prefs, "a", "g3", true, "", {}, {}});
    CHECK(none.list().empty() && !none.any_active() && !fs::exists(prefs));  // (no folder: nothing found, nothing written)

    put(mods / "b" / "mod.json", "\xef\xbb\xbf{\"name\": \"Bee\", \"author\": \"Me\", \"version\": \"2\", \"description\": \"Buzz\", \"priority\": 0}");
    put(mods / "a" / "mod.json", "{\"name\": 7}");
    put(mods / "top" / "mod.json", "{\"priority\": 5, \"game\": \"g3\"}");
    put(mods / "half" / "mod.json", "{\"priority\": 5.5, \"name\": \"" + std::string(39, 'x') + "\xc3\xa0\"}");
    put(mods / "broken" / "mod.json", "{\"name\": ");
    put(mods / "other" / "mod.json", "{\"game\": \"g1\"}");
    put(mods / "bare" / "textures" / "x.png", "x");
    put(mods / "coded" / "mod.json", "{}");
    put(mods / "coded" / "plugin" / "a.cpp", "x");
    put(mods / fs::path(u8"città") / "mod.json", "{\"needs\": \"moon\"}");
    put(mods / "needy-one" / "mod.json", "{\"name\": \"Needy One\", \"needs\": \"a game\"}");
    put(mods / "_dump" / "mod.json", "{}");
    put(mods / ".git" / "mod.json", "{}");
    put(mods / "readme.txt", "x");
    std::vector<std::string> log;
    auto config = [&](const fs::path& choices) {
        Config c;
        c.mods = mods;
        c.choices = choices;
        c.about = "the mods on and off";
        c.game = "g3";
        c.code_subtree = "plugin";
        c.check = [](Mod& m, const rac::net::Json& j) -> std::string {
            m.needs_game = j["needs"].text() == "a game";
            return m.needs_game ? "Needs Game Two" : j["needs"].text() == "moon" ? "needs the moon" : "";
        };
        c.log = [&](const std::string& s) { log.push_back(s); };
        return c;
    };
    Library l;
    l.find(config(prefs));
    std::string order;
    for (const Mod& m : l.list()) order += m.folder + (m.active ? "+ " : "- ");
    CHECK(order == "top+ a+ b+ bare- broken- città- coded- half+ needy-one- other- ");
    CHECK(log.size() == l.list().size());
    auto at = [&](const Library& x, const std::string& f) {
        for (size_t i = 0; i < x.list().size(); ++i)
            if (x.list()[i].folder == f) return i;
        return x.list().size();
    };
    const Mod& b = l.list()[at(l, "b")];
    CHECK(b.name == "Bee" && b.author == "Me" && b.version == "2" && b.description == "Buzz");
    CHECK(l.list()[at(l, "a")].name == "a");                              // (a name that is no text)
    CHECK(l.list()[at(l, "half")].name == std::string(39, 'x'));          // (cut between letters)
    CHECK(l.list()[at(l, "half")].priority == 0);
    CHECK(!l.list()[at(l, "other")].error.empty() && !l.list()[at(l, "bare")].error.empty());
    CHECK(l.list()[at(l, "città")].enabled && l.list()[at(l, "città")].wait == "needs the moon");
    CHECK(!l.list()[at(l, "coded")].enabled);  // (code: off until the player says so)
    CHECK(!l.restart_pending() && !fs::exists(prefs));

    // the page on it: the code asks first, then the choice is kept for the next start; lines of mods not found stay
    put(prefs, "# old\ngone away off\r\nnonsense\nb on\n");
    l.find(config(prefs));
    LibrarySource source(l);
    Menu menu(source, 8);
    const int coded = static_cast<int>(at(l, "coded")), bee = static_cast<int>(at(l, "b"));
    menu.step(coded);
    CHECK(menu.row_state(coded) == RowState::kConfirm && !l.list()[at(l, "coded")].enabled);
    menu.step(coded);
    CHECK(menu.row_state(coded) == RowState::kOnNext);
    menu.step(bee);
    CHECK(menu.row_state(bee) == RowState::kOffNext && l.restart_pending() && l.list()[at(l, "b")].active);
    menu.step(static_cast<int>(at(l, "broken")));
    CHECK(menu.row_state(static_cast<int>(at(l, "broken"))) == RowState::kBroken);
    CHECK(menu.row_state(static_cast<int>(at(l, "città"))) == RowState::kSetup);
    CHECK(menu.value(static_cast<int>(at(l, "città")), Lang::kEn) == "Needs setup");
    // another game is missing, not a build: the row says so, the help with the mod's name; turned off, neither does
    const int needy = static_cast<int>(at(l, "needy-one"));
    CHECK(!l.list()[at(l, "needy-one")].active && menu.row_state(needy) == RowState::kNeedsGame);
    CHECK(menu.value(needy, Lang::kEn) == "Needs a game" && menu.value(needy, Lang::kIt) == "Serve un gioco");
    CHECK(menu.help(needy, Lang::kEn) == "Needy One: Needs Game Two");
    menu.step(needy);
    CHECK(menu.row_state(needy) == RowState::kOff && menu.help(needy, Lang::kEn).empty());
    menu.step(needy);
    CHECK(get(prefs) == "# the mods on and off\n# (on-code: on, its code confirmed)\na on\nb off\ncittà on\ncoded on-code\ngone away off\nhalf on\nneedy-one on\ntop on\n");
    Library again;
    again.find(config(prefs));
    CHECK(again.list()[at(again, "coded")].active && !again.list()[at(again, "b")].active && !again.restart_pending());

    // a test run: no choices read or written, every mod on
    Library test;
    test.find(config({}));
    CHECK(test.list()[at(test, "b")].active);
    const std::string before = get(prefs);
    test.set_enabled(at(test, "b"), false);
    CHECK(get(prefs) == before);

    // a game whose mods need no manifest
    Config c = config({});
    c.manifest_needed = false;
    test.find(c);
    CHECK(test.list()[at(test, "bare")].active && test.list()[at(test, "bare")].name == "bare" && !test.list()[at(test, "broken")].active);
    // the builds: one whose mod's folder is gone is still a mod, one of a mod that is there is not listed twice
    put(root / "made" / "gone" / "textures" / "x", "x");
    put(root / "made" / "b" / "textures" / "x", "x");
    c.builds = root / "made";
    test.find(c);
    CHECK(test.list().size() == 11 && test.list()[at(test, "gone")].active && test.list()[at(test, "gone")].dir.empty());
    CHECK(!test.list()[at(test, "b")].dir.empty());
    LibrarySource found(test);  // (a mod of another game's says so, not that its mod.json is broken)
    const Menu page(found, 11);
    CHECK(page.help(static_cast<int>(at(test, "other")), Lang::kEn) == "other: It is for another game.");
    CHECK(page.help(static_cast<int>(at(test, "broken")), Lang::kEn) == "broken: Its mod.json could not be read.");
    CHECK(notice(2, Lang::kIt) == "Mod attive: 2");
}

// ---- the builds ----
void builds(const fs::path& root) {
    const fs::path mods = root / "mods", made = root / "made";
    std::string disc(16 * 2048, '\0');
    for (size_t i = 0; i < disc.size(); ++i) disc[i] = static_cast<char>(i / 2048 + 1);
    auto patch = [&](const char* mod, unsigned lba, char with, bool right) {
        char name[32], orig[64];
        std::snprintf(name, sizeof name, "%08x", lba);
        const auto stamp = rac::content::SectorOverlay::stamp(disc.data() + (right ? lba : 0) * 2048, 2048);
        std::snprintf(orig, sizeof orig, "fnv1a64 %016llx", static_cast<unsigned long long>(stamp));
        put(made / mod / "sectors" / (std::string(name) + ".bin"), std::string(2048, with));
        put(made / mod / "sectors" / (std::string(name) + ".orig"), orig);
    };
    for (const char* m : {"one", "two", "off"}) put(mods / m / "mod.json", "{}");
    put(mods / "two" / "mod.json", "{\"priority\": 9}");
    put(root / "mods.txt", "off off\n");
    patch("one", 3, 'a', true);
    patch("one", 5, 'a', true);
    patch("one", 7, 'a', false);  // (made from another disc)
    patch("two", 3, 'b', true);
    patch("off", 9, 'c', true);
    put(made / "one" / "textures" / "t", "one");
    put(made / "two" / "textures" / "t", "two");
    put(made / "off" / "textures" / "u", "off");
    Library l;
    l.find({mods, {}, root / "mods.txt", "", "", true, "", {}, {}});
    Builds b;
    auto read = [&](std::uint64_t lba, std::uint64_t n, void* dst) {
        if ((lba + n) * 2048 > disc.size()) return false;
        std::memcpy(dst, disc.data() + lba * 2048, n * 2048);
        return true;
    };
    b.set(l, made, {16, read}, {});
    std::string got = disc;
    b.disc_sectors(0, 16, got.data());
    std::string want = disc;
    want.replace(3 * 2048, 2048, std::string(2048, 'b'));
    want.replace(5 * 2048, 2048, std::string(2048, 'a'));
    CHECK(got == want);
    CHECK(get(b.file("textures", "t", "none")) == "two");
    CHECK(b.file("textures", "u", "none") == "none");

    Builds empty;  // (no mods: every read what it was)
    Library nothing;
    nothing.find({root / "not there", {}, {}, "", "", true, "", {}, {}});
    empty.set(nothing, made, {16, read}, {});
    got = disc;
    empty.disc_sectors(0, 16, got.data());
    CHECK(empty.empty() && got == disc && empty.file("textures", "t", "own") == "own");
}

// ---- the game's folder, and the setup's cook of it (no Python: a step that cannot run) ----
void installed(const fs::path& root) {
    const fs::path was = fs::current_path();
    fs::create_directories(root);
    fs::current_path(root);
    const std::vector<Step> steps = {texture_step(), {{"levels", "levels", 1}, "sectors"}};
    int asked = 0;
    const Setup setup{"g3", "test", steps, [&] {
        ++asked;
        return Builds::Disc{};
    }};
    Installed none(setup);
    CHECK(none.library().list().empty() && none.builds().empty() && asked == 0);
    put("mods/m/textures/a/0.png", "x");
    put("mods/plain/readme.txt", "x");
    put("assets/generated/mods/gone/textures/a.mrpt", "gone");
    put("assets/generated/mods/m/textures/a.mrpt", "of an earlier cook");
    put("assets/generated/mods/plain/sectors/00000001.bin", "of an earlier cook");
    Installed some(setup);
    CHECK(some.library().list().size() == 3 && some.library().active_count() == 2 && asked == 1);
    CHECK(some.library().list()[1].folder == "m" && some.library().list()[1].wait.find("needs setup") == 0);
    CHECK(get(some.builds().file("textures", "a.mrpt", "own")) == "gone");
    CHECK(cook_all(steps, "mods", "assets/generated/mods", "assets", "no tools here") == 1);
    CHECK(!fs::exists("assets/generated/mods/gone") && !fs::exists("assets/generated/mods/m/textures") && !fs::exists("assets/generated/mods/plain/sectors"));
    fs::current_path(was);
}
}  // namespace

int main(int argc, char** argv) {
    const fs::path root = fs::path(argc > 1 ? argv[1] : "scratch");
    fs::remove_all(root);
    same_as_rac1();
    library(root / "library");
    builds(root / "builds");
    rac::platform::set_environment("RAC9_HEADLESS", "1");  // (the player's own config folder is not read)
    installed(root / "installed");
    std::printf(g_failed == 0 ? "mods: passed\n" : "mods: %d FAILED\n", g_failed);
    return g_failed == 0 ? 0 : 1;
}
