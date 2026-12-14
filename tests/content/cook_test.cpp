// tests/content: rac::content's cooker interface (cook.h; docs/modding.md, step M4):
//   cook_test <scratch dir>                         the stamps against rac1's own (rac1_reference.h) on random mods, the checks
//   cook_test --mod <mod dir> <level stamp> <plugin stamp>   a real mod against the stamps its build records hold
#include <rac/content/cook.h>

#include "rac1_reference.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <string>

namespace fs = std::filesystem;
using namespace rac::content;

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

int main(int argc, char** argv) {
    if (argc == 5 && std::strcmp(argv[1], "--mod") == 0) {
        const fs::path mod = argv[2];
        const std::string level = stamp_text(inputs_stamp(mod, {"level"}, {"mod.json"}));
        const std::string plugin = stamp_text(inputs_stamp(mod, {"plugin"}, {}));
        std::printf("level %s (its build's %s), plugin %s (its build's %s)\n", level.c_str(), argv[3], plugin.c_str(), argv[4]);
        return level == argv[3] && plugin == argv[4] ? 0 : 1;
    }
    const fs::path root = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "rac_cook_test";
    std::mt19937 rng(7);
    for (int round = 0; round < 50; ++round) {
        fs::remove_all(root);
        const fs::path mod = root / "mod";
        const int n = static_cast<int>(rng() % 12);
        for (int i = 0; i < n; ++i) {
            const char* subs[] = {"level", "level/sub", "plugin", "other"};
            std::string bytes(static_cast<size_t>(rng() % 70000), '\0');  // (past the 64 KB buffer sometimes)
            for (char& c : bytes) c = static_cast<char>(rng());
            put(mod / subs[rng() % 4] / ("f" + std::to_string(rng() % 6) + ".bin"), bytes);
        }
        if (rng() % 2) put(mod / "mod.json", "{\"name\": \"x\"}");
        CHECK(inputs_stamp(mod, {"level"}, {"mod.json"}) == rac1ref::mods_level_inputs_stamp(mod));
        CHECK(inputs_stamp(mod, {"plugin"}, {}) == rac1ref::mods_plugin_inputs_stamp(mod));
    }
    // the checks, in rac1's words
    const fs::path build = root / "build";
    fs::remove_all(build);
    const std::uint64_t st = 0x5cd7b796e6d9d76full;
    const std::vector<std::string> outs = {"data.wad", "gameplay.bin"};
    CHECK(build_check(build, std::nullopt, 9, st, outs) == "needs setup (no build in " + build.generic_string() + ": run the setup)");
    CHECK(build_check(build, BuildRecord{true, {}, {}}, 9, st, outs) == "needs setup (its build.json is damaged)");
    CHECK(build_check(build, BuildRecord{false, 8, "5cd7b796e6d9d76f"}, 9, st, outs) == "needs setup (built by another version)");
    CHECK(build_check(build, BuildRecord{false, 9, "0000000000000000"}, 9, st, outs) == "needs setup (the mod's files changed since its build)");
    CHECK(build_check(build, BuildRecord{false, 9, "5cd7b796e6d9d76f"}, 9, st, outs) == "needs setup (its build has no data.wad)");
    put(build / "data.wad", "w");
    put(build / "gameplay.bin", "g");
    CHECK(build_check(build, BuildRecord{false, 9, "5cd7b796e6d9d76f"}, 9, st, outs).empty());
    BuildWords plugin_words;
    plugin_words.versioned = false;
    CHECK(build_check(build, BuildRecord{false, std::nullopt, "5cd7b796e6d9d76f"}, 0, st, outs, plugin_words).empty());
    fs::remove_all(root);
    if (g_fail == 0) std::printf("cook: all checks passed (50 random mods' stamps against rac1's; the build checks)\n");
    return g_fail == 0 ? 0 : 1;
}
