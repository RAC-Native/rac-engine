// tests/content: rac::content::ContentFs on folders made here (docs/modding.md, section 11, M0).
#include <rac/content/content_fs.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using rac::content::ContentFs;
using rac::content::Policy;

static int g_fail = 0;
#define CHECK(c)                                                    \
    do {                                                            \
        if (!(c)) {                                                 \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                               \
        }                                                           \
    } while (0)

static void put(const fs::path& p, const std::string& bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << bytes;
}

int main(int argc, char** argv) {
    const fs::path root = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "rac_content_test";
    fs::remove_all(root);
    put(root / "assets/disc/levels/level03/data.wad", "ORIGINAL");
    put(root / "mods/a/disc/levels/level03/data.wad", "MODA____");   // the same size (8)
    put(root / "mods/b/disc/levels/level03/data.wad", "MODB____");   // the same size, lower priority
    put(root / "mods/c/disc/levels/level03/data.wad", "TOOLONG!!");  // another size: refused under kSameSize
    put(root / "mods/a/textures/00ff.png", "a");
    put(root / "mods/b/textures/00ff.png", "b");
    put(root / "mods/b/textures/sub/1234.png", "b");
    put(root / "mods/a/program/rac.bin", "x");

    std::vector<std::string> lines;
    ContentFs cfs;
    cfs.set_base(root / "assets");
    cfs.set_log([&](const std::string& l) { lines.push_back(l); });

    // nothing mounted: the base's path, string for string
    CHECK(cfs.resolve("disc/levels/level03/data.wad").path == root / "assets" / "disc/levels/level03/data.wad");
    CHECK(cfs.resolve("disc/levels/level03/data.wad").from == nullptr);

    cfs.add_mount({"c", root / "mods/c", 5});
    cfs.add_mount({"b", root / "mods/b", 0});
    cfs.add_mount({"a", root / "mods/a", 0});
    // load order: priority high to low, then name
    CHECK(cfs.mounts().size() == 3 && cfs.mounts()[0].name == "c" && cfs.mounts()[1].name == "a" && cfs.mounts()[2].name == "b");

    // kReplace (the default): c wins whatever its size; a and b logged as conflicts
    auto r = cfs.resolve("disc/levels/level03/data.wad");
    CHECK(r.from != nullptr && r.from->name == "c");

    // kSameSize: c refused (logged), a wins over b (conflict logged); without a size, the base's
    cfs.set_policy("disc/", Policy::kSameSize);
    lines.clear();
    r = cfs.resolve("disc/levels/level03/data.wad", 8);
    CHECK(r.from != nullptr && r.from->name == "a");
    CHECK(r.path == root / "mods/a" / "disc/levels/level03/data.wad");
    CHECK(lines.size() == 2);
    CHECK(cfs.resolve("disc/levels/level03/data.wad").from == nullptr);
    // said once
    lines.clear();
    cfs.resolve("disc/levels/level03/data.wad", 8);
    CHECK(lines.empty());

    // kDeny: never from a mount; the longest prefix wins
    cfs.set_policy("program/", Policy::kDeny);
    CHECK(cfs.resolve("program/rac.bin").from == nullptr);
    cfs.set_policy("disc/levels/level03/", Policy::kDeny);
    CHECK(cfs.resolve("disc/levels/level03/data.wad", 8).from == nullptr);
    CHECK(cfs.policy_of("disc/toc/x.vag") == Policy::kSameSize);

    // paths that climb out or are absolute are never looked up in the mounts
    CHECK(cfs.resolve("../mods/a/textures/00ff.png").from == nullptr);
    CHECK(cfs.resolve((root / "mods/a/textures/00ff.png").string()).from == nullptr);

    // a missing file: the base's path
    CHECK(cfs.resolve("textures/none.png").path == root / "assets" / "textures/none.png");

    // list: every name once, the winner first in load order
    auto all = cfs.list("textures");
    CHECK(all.size() == 2);
    CHECK(all.size() == 2 && all[0].first == "00ff.png" && all[0].second.from->name == "a");
    CHECK(all.size() == 2 && all[1].first == "sub/1234.png" && all[1].second.from->name == "b");

    // mods_wanted: RAC9_MODS
#if defined(_WIN32)
    _putenv_s("RAC9_MODS", "");
#else
    unsetenv("RAC9_MODS");
#endif
    CHECK(rac::content::mods_wanted(false) && !rac::content::mods_wanted(true));
#if !defined(_WIN32)
    setenv("RAC9_MODS", "1", 1);
    CHECK(rac::content::mods_wanted(true));
    setenv("RAC9_MODS", "0", 1);
    CHECK(!rac::content::mods_wanted(false));
#endif

    fs::remove_all(root);
    if (g_fail == 0) std::printf("content_fs: all checks passed\n");
    return g_fail == 0 ? 0 : 1;
}
