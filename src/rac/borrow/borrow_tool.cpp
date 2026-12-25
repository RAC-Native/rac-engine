// rac-borrow: what the player's own discs have for a mod to borrow (docs/other-games.md). Only reads them.
//
//   rac-borrow games                          the games found on this computer, with their discs
//   rac-borrow levels <game>                  the levels of its first disc
//   rac-borrow list <game> <level> [kind]     that level's textures: id, size, mips, print ("is" in a mod's "borrows")
//   rac-borrow get <id> <file.mrpt>           one texture written (tools/cook/textures.py makes a PNG of it). The disc's content: not to be shared
//   rac-borrow check <game> [folder]          every texture of every level decoded, and counted; with the folder of a setup's
//                                             assets/generated/mrp/moby, the mobys' compared with its level<n>/textures.mrpt
//
// A game is rac1, rac2, rac3 or dl; its image may be given with <P>ISO (docs/other-games.md, section 1).
#include <rac/borrow/borrow.h>
#include <rac/formats/mrp_textures.h>
#include <rac/platform/platform.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

using namespace rac;
using formats::TextureKind;

namespace {

std::string shown(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return {s.begin(), s.end()};
}

bool decode(const formats::LevelCore& core, TextureKind kind, std::size_t i, formats::Texture& out, std::string& error) {
    const bool bank = kind == TextureKind::Particle || kind == TextureKind::Effect;
    return bank ? formats::decode_bank_texture(core, kind, i, out, error)
                : formats::decode_texture(core, core.textures[static_cast<std::size_t>(kind)][i], out, error);
}

bool open(const char* name, borrow::LevelDisc& disc) {
    const auto game = games::from_id(name);
    if (!game) {
        std::fprintf(stderr, "%s is no game. The games:", name);
        for (const games::Game g : games::kGames) std::fprintf(stderr, " %s", games::id(g));
        std::fprintf(stderr, "\n");
        return false;
    }
    const auto discs = games::discs(*game);
    if (discs.empty()) return std::fprintf(stderr, "no disc of %s found on this computer\n", games::title(*game)), false;
    std::string error;
    if (disc.open(*game, discs[0].image, error)) return true;
    return std::fprintf(stderr, "%s: %s\n", shown(discs[0].image).c_str(), error.c_str()), false;
}

int list_games() {
    for (const games::Game g : games::kGames) {
        const auto game = games::installed(g);
        const auto discs = games::discs(g);
        std::printf("%-5s %s: %s\n", games::id(g), games::title(g), game ? shown(game->folder).c_str() : "not installed");
        for (const games::Disc& d : discs)
            std::printf("      %s %s %s  %s\n", d.boot.c_str(), d.version.c_str(), d.region.empty() ? "(region not known)" : d.region.c_str(), shown(d.image).c_str());
    }
    return 0;
}

int list(const borrow::LevelDisc& disc, int level, const char* only) {
    formats::LevelCore core;
    std::string error;
    if (!disc.read_core(level, core, error)) return std::fprintf(stderr, "%s\n", error.c_str()), 1;
    for (int k = 0; k < static_cast<int>(TextureKind::Count); ++k) {
        const auto kind = static_cast<TextureKind>(k);
        if (only != nullptr && std::strcmp(only, formats::texture_kind_name(kind)) != 0) continue;
        for (std::size_t i = 0; i < core.textures[static_cast<std::size_t>(k)].size(); ++i) {
            const std::string id = borrow::to_string({disc.game(), level, kind, static_cast<std::uint32_t>(i)});
            formats::Texture t;
            if (!decode(core, kind, i, t, error)) std::printf("%-32s %s\n", id.c_str(), error.c_str());
            else if (t.mips.empty()) std::printf("%-32s %4u x %-4u (its texels are in another level)\n", id.c_str(), t.width, t.height);
            else std::printf("%-32s %4u x %-4u mips %zu  %s\n", id.c_str(), t.width, t.height, t.mips.size(), borrow::print(t).c_str());
        }
    }
    return 0;
}

int check(const borrow::LevelDisc& disc, const char* folder) {
    int bad = 0;
    std::printf("disc %s\n", disc.print().c_str());
    for (const int level : disc.levels()) {
        formats::LevelCore core;
        std::string error;
        if (!disc.read_core(level, core, error)) {
            std::printf("%s\n", error.c_str());
            ++bad;
            continue;
        }
        std::printf("level %d:", level);
        for (int k = 0; k < static_cast<int>(TextureKind::Count); ++k) {
            std::size_t good = 0, elsewhere = 0, wrong = 0;
            const auto& table = core.textures[static_cast<std::size_t>(k)];
            std::string first;
            for (std::size_t i = 0; i < table.size(); ++i) {
                formats::Texture t;
                if (!decode(core, static_cast<TextureKind>(k), i, t, error)) {
                    if (wrong++ == 0) first = std::to_string(i) + ": " + error;
                } else {
                    ++(t.mips.empty() ? elsewhere : good);
                }
            }
            std::printf(" %s %zu", formats::texture_kind_name(static_cast<TextureKind>(k)), good);
            if (elsewhere != 0) std::printf(" (%zu elsewhere)", elsewhere);
            if (wrong != 0) std::printf(" (%zu WRONG, first %s)", wrong, first.c_str());
            bad += wrong != 0;
        }
        if (folder != nullptr) {
            const std::string file = std::string(folder) + "/level" + std::to_string(level) + "/textures.mrpt";
            std::vector<formats::Texture> theirs;
            const auto& table = core.textures[static_cast<std::size_t>(TextureKind::Moby)];
            if (!formats::read_textures(file, theirs, error)) {
                std::printf("  %s", error.c_str());
                ++bad;
            } else {
                std::size_t same = 0, compared = 0, other = 0, unlike = 0;
                std::string first;
                for (const formats::Texture& o : theirs) {
                    formats::Texture t;
                    if (o.index >= table.size() || o.mips.empty() || !decode(core, TextureKind::Moby, o.index, t, error) || t.mips.empty()) continue;
                    ++compared;
                    const std::size_t n = std::min(t.mips.size(), o.mips.size());
                    same += t.width == o.width && t.height == o.height && t.palette == o.palette && std::equal(t.mips.begin(), t.mips.begin() + static_cast<std::ptrdiff_t>(n), o.mips.begin());
                    other += t.mips.size() != o.mips.size();
                    if (t.mips.size() != table[o.index].levels && unlike++ == 0)
                        first = std::to_string(o.index) + ": " + std::to_string(t.mips.size()) + " here, " + std::to_string(table[o.index].levels) + " in its record, " + std::to_string(o.mips.size()) + " in the setup's";
                }
                std::printf("  against the setup's: %zu of %zu the same, %zu with another number of mips", same, compared, other);
                if (unlike != 0) std::printf(", %zu WITHOUT ALL ITS RECORD'S (first %s)", unlike, first.c_str());
                bad += same != compared || compared == 0 || unlike != 0;
            }
        }
        std::printf("\n");
    }
    std::printf(bad == 0 ? "all read\n" : "%d WRONG\n", bad);
    return bad == 0 ? 0 : 1;
}

int get(const char* text, const char* file) {
    const auto id = borrow::parse_id(text);
    if (!id) return std::fprintf(stderr, "%s is not <game>:<level>:texture:<kind>.<number>\n", text), 2;
    borrow::Store store({});
    const auto a = store.get({{text, {*id}, "", false}});
    std::string error;
    if (!a[0]) return std::fprintf(stderr, "%s\n", a[0].said.c_str()), 1;
    if (!formats::write_textures(file, {a[0].texture}, error)) return std::fprintf(stderr, "%s\n", error.c_str()), 1;
    std::printf("%s  %s\n", borrow::print(a[0].texture).c_str(), file);
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    const std::string what = argc > 1 ? argv[1] : "";
    if (what == "games" && argc == 2) return list_games();
    if (what == "get" && argc == 4) return get(argv[2], argv[3]);
    borrow::LevelDisc disc;
    if (what == "levels" && argc == 3) {
        if (!open(argv[2], disc)) return 1;
        for (const int l : disc.levels()) std::printf("%d\n", l);
        return 0;
    }
    if (what == "list" && (argc == 4 || argc == 5)) return open(argv[2], disc) ? list(disc, std::atoi(argv[3]), argc == 5 ? argv[4] : nullptr) : 1;
    if (what == "check" && (argc == 3 || argc == 4)) return open(argv[2], disc) ? check(disc, argc == 4 ? argv[3] : nullptr) : 1;
    std::fprintf(stderr, "rac-borrow games | levels <game> | list <game> <level> [kind] | get <id> <file.mrpt> | check <game> [folder]\n");
    return 2;
}
