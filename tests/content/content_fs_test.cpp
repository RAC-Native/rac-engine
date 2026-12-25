// tests/content: rac::content::ContentFs on folders made here (docs/modding.md, section 11, M0 and M1):
//   1. its own rules (policies, order, paths that climb out, mods_wanted);
//   2. against rac1's own lookups (rac1_reference.h, copied from rac1-native-game): on random sets of mods, the same file
//      chosen and the same log lines, in the same order and on the same stream, for every disc path and the textures' list.
#include <rac/content/content_fs.h>

#include "rac1_reference.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using rac::content::ContentFs;
using rac::content::LogLevel;
using rac::content::Policy;

static int g_fail = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                                         \
        }                                                                     \
    } while (0)

static void put(const fs::path& p, const std::string& bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << bytes;
}

struct Captured {
    std::vector<rac1ref::Line> lines;
    void attach(ContentFs& c) {
        c.set_log([this](LogLevel lv, const std::string& l) { lines.push_back({lv == LogLevel::kWarn, l}); });
    }
};

static bool same_lines(const std::vector<rac1ref::Line>& a, const std::vector<rac1ref::Line>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].err != b[i].err || a[i].text != b[i].text) return false;
    return true;
}

static void own_rules(const fs::path& root) {
    fs::remove_all(root);
    put(root / "assets/disc/levels/level03/data.wad", "ORIGINAL");
    put(root / "mods/a/disc/levels/level03/data.wad", "MODA____");   // the same size (8)
    put(root / "mods/b/disc/levels/level03/data.wad", "MODB____");   // the same size, after a by name
    put(root / "mods/c/disc/levels/level03/data.wad", "TOOLONG!!");  // another size
    put(root / "mods/a/program/rac.bin", "x");

    ContentFs cfs;
    Captured cap;
    cfs.set_base(root / "assets");
    cap.attach(cfs);
    // nothing mounted: the base's path, string for string
    CHECK(cfs.resolve("disc", "levels/level03/data.wad").path == root / "assets" / "disc" / "levels/level03/data.wad");
    CHECK(cfs.resolve("disc", "levels/level03/data.wad").from == nullptr);

    cfs.add_mount({"c", root / "mods/c", 5});
    cfs.add_mount({"b", root / "mods/b", 0});
    cfs.add_mount({"a", root / "mods/a", 0});
    CHECK(cfs.mounts().size() == 3 && cfs.mounts()[0].name == "c" && cfs.mounts()[1].name == "a" && cfs.mounts()[2].name == "b");

    // kReplace (the default): c wins whatever its size
    auto r = cfs.resolve("disc", "levels/level03/data.wad");
    CHECK(r.from != nullptr && r.from->name == "c");
    // kSameSize: c refused, a over b; without a size, the base's
    cfs.set_policy("disc", Policy::kSameSize, "disc file");
    cap.lines.clear();
    r = cfs.resolve("disc", "levels/level03/data.wad", 8);
    CHECK(r.from != nullptr && r.from->name == "a" && r.path == root / "mods/a/disc/levels/level03/data.wad");
    CHECK(cap.lines.size() == 3 && cap.lines[2].text == "[mods] disc file levels/level03/data.wad from a" && !cap.lines[2].err);
    CHECK(cfs.resolve("disc", "levels/level03/data.wad").from == nullptr);
    // kDeny; a deeper subtree's policy wins
    cfs.set_policy("program", Policy::kDeny);
    CHECK(cfs.resolve("program", "rac.bin").from == nullptr);
    cfs.set_policy("disc/levels/level03", Policy::kDeny);
    CHECK(cfs.resolve("disc", "levels/level03/data.wad", 8).from == nullptr);
    CHECK(cfs.policy_of("disc", "toc/x.vag") == Policy::kSameSize);
    CHECK(cfs.policy_of("discs", "x") == Policy::kReplace);
    // paths that climb out or are absolute
    CHECK(cfs.resolve("disc", "../program/rac.bin").from == nullptr);
    CHECK(cfs.resolve("", (root / "mods/a/program/rac.bin").string()).from == nullptr);
    // a missing file: the base's path
    CHECK(cfs.resolve("textures", "none.png").path == root / "assets" / "textures" / "none.png");

    // mods_wanted: RAC9_MODS (the test's description's prefix)
#if !defined(_WIN32)
    unsetenv("RAC9_MODS");
    CHECK(rac::content::mods_wanted(false) && !rac::content::mods_wanted(true));
    setenv("RAC9_MODS", "1", 1);
    CHECK(rac::content::mods_wanted(true));
    setenv("RAC9_MODS", "0", 1);
    CHECK(!rac::content::mods_wanted(false));
    unsetenv("RAC9_MODS");
#endif
    fs::remove_all(root);
}

// The mods' list as a game keeps it (a mod turned off, another priority, a file added), and files that are links
static void changes_and_links(const fs::path& root) {
    fs::remove_all(root);
    put(root / "a/textures/one.png", "a");
    put(root / "b/textures/one.png", "b");
    put(root / "store/big.png", "linked");
    ContentFs cfs;
    cfs.set_base(root / "assets");
    const auto from = [&](const char* rel) { return cfs.resolve("textures", rel).from ? cfs.resolve("textures", rel).from->name : std::string(); };
    cfs.add_mount({"a", root / "a", 0});
    cfs.add_mount({"b", root / "b", 0});
    CHECK(from("one.png") == "a");
    cfs.add_mount({"b", root / "b", 1});  // (the same name again: instead of the first, not beside it)
    CHECK(cfs.mounts().size() == 2 && from("one.png") == "b" && cfs.list("textures").size() == 1);
    put(root / "a/textures/two.png", "a");
    CHECK(from("two.png").empty());  // (each mount is read once)
    cfs.clear_mounts();
    CHECK(cfs.mounts().empty() && from("one.png").empty() && cfs.list("textures").empty());
    cfs.add_mount({"a", root / "a", 0});
    CHECK(from("two.png") == "a");
    cfs.set_policy("textures", Policy::kDeny);
    CHECK(from("two.png").empty() && cfs.list("textures").empty());
    cfs.set_policy("textures", Policy::kReplace);  // (set again: the last holds)
    CHECK(from("two.png") == "a" && cfs.policy_of("textures", "two.png") == Policy::kReplace);

    // a file of the mod that is a link to one elsewhere, and a mod's folder that is a link
    std::error_code ec;
    fs::create_directories(root / "c/textures/sub");
    fs::create_symlink(fs::absolute(root / "store/big.png"), root / "c/textures/sub/big.png", ec);
    if (!ec) fs::create_directory_symlink(fs::absolute(root / "c"), root / "d", ec);
    if (ec) {
        std::printf("content_fs: no links here (%s): not checked\n", ec.message().c_str());
    } else {
        for (const char* mod : {"c", "d"}) {
            cfs.clear_mounts();
            cfs.add_mount({mod, root / mod, 0});
            const auto list = cfs.list("textures");
            CHECK(list.size() == 1 && list[0].first == "sub/big.png" && from("sub/big.png") == mod);
        }
    }
    fs::remove_all(root);
}

// Random sets of mods, each compared with rac1's lookups
static void against_rac1(const fs::path& root, unsigned seed) {
    std::mt19937 rng(seed);
    auto pick = [&](int n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); };
    fs::remove_all(root);
    const std::vector<std::string> disc_names = {"levels/level03/data.wad", "levels/level03/hdr.vag", "toc/row_1234.vag",
                                                 "toc/row_9.vag", "a.bin", "levels/level16/data.wad"};
    const std::vector<std::string> tex_names = {"3f2a9c0d11e4b7a2.png", "3F2A9C0D11E4B7A2.png", "00ff00ff00ff00ff.png",
                                                "sub/1234567890abcdef.png", "readme.txt"};
    const int n_mods = 1 + pick(5);
    std::vector<rac1ref::ModInfo> mods;
    std::set<std::string> names;
    for (int i = 0; i < n_mods; ++i) {
        std::string name;
        do name = std::string(1, static_cast<char>('a' + pick(8))) + std::to_string(pick(3)); while (!names.insert(name).second);
        rac1ref::ModInfo m{name, root / "mods" / name, pick(3) - 1, true};
        for (const std::string& d : disc_names)
            if (pick(2)) put(m.dir / "disc" / d, std::string(static_cast<size_t>(4 + pick(3)), 'x'));
        for (const std::string& t : tex_names)
            if (pick(2)) put(m.dir / "textures" / t, "t");
        mods.push_back(m);
    }
    // the load order (rac1's: priority high to low, then the folder's name)
    std::stable_sort(mods.begin(), mods.end(), [](const auto& a, const auto& b) {
        return a.priority != b.priority ? a.priority > b.priority : a.folder < b.folder;
    });
    rac1ref::g_mods = mods;
    delete rac1ref::g_disc;
    rac1ref::g_disc = nullptr;

    ContentFs cfs;
    Captured cap;
    cfs.set_base(root / "assets");
    cfs.set_policy("disc", Policy::kSameSize, "disc file");
    cap.attach(cfs);
    for (auto it = mods.rbegin(); it != mods.rend(); ++it) cfs.add_mount({it->folder, it->dir, it->priority});  // (any order)

    for (const std::string& d : disc_names) {
        for (std::uint64_t size = 4; size <= 6; ++size) {
            rac1ref::g_lines.clear();
            cap.lines.clear();
            const fs::path want = rac1ref::mods_disc_file(d, size);
            const auto got = cfs.resolve("disc", d, size);
            const fs::path got_path = got.from != nullptr ? got.path : fs::path();
            CHECK(want == got_path);
            CHECK(same_lines(rac1ref::g_lines, cap.lines));
            if (want != got_path || !same_lines(rac1ref::g_lines, cap.lines))
                std::fprintf(stderr, "  seed %u, %s size %llu\n", seed, d.c_str(), static_cast<unsigned long long>(size));
        }
    }
    rac1ref::g_lines.clear();
    cap.lines.clear();
    const auto want = rac1ref::mods_files("textures");
    const auto got = cfs.list("textures");
    bool same = want.size() == got.size();
    for (size_t i = 0; same && i < want.size(); ++i) same = want[i].first == got[i].first && want[i].second == got[i].second.path;
    CHECK(same);
    CHECK(same_lines(rac1ref::g_lines, cap.lines));
    if (!same || !same_lines(rac1ref::g_lines, cap.lines)) std::fprintf(stderr, "  seed %u, textures\n", seed);
    fs::remove_all(root);
}

int main(int argc, char** argv) {
    const fs::path root = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "rac_content_test";
    own_rules(root);
    changes_and_links(root);
    for (unsigned seed = 1; seed <= 200; ++seed) against_rac1(root, seed);
    if (g_fail == 0) std::printf("content_fs: all checks passed (own rules; 200 random sets of mods against rac1's lookups)\n");
    return g_fail == 0 ? 0 : 1;
}
