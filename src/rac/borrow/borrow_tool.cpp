// rac-borrow: what the player's own discs have for a mod to borrow (docs/other-games.md). Only reads them.
//
//   rac-borrow games                          the games found on this computer, with their discs
//   rac-borrow levels <game>                  the levels of its first disc
//   rac-borrow list <game> <level> [kind]     that level's textures (tfrag, moby, tie, shrub, ...) and sounds (kind "sound"): id, what it is,
//                                             print ("is" in a mod's "borrows")
//   rac-borrow get <id> <file>                one written: a texture as .mrpt (tools/cook/textures.py makes a PNG of it), a sound as .vag, or as
//                                             .wav to listen to. The disc's content: not to be shared
//   rac-borrow check <game> [folder]          every texture and sound of every level read, and counted; with the folder of a setup's
//                                             assets/generated/mrp/moby, the mobys' compared with its level<n>/textures.mrpt
//
// A game is rac1, rac2, rac3 or dl; its image may be given with <P>ISO (docs/other-games.md, section 1).
#include <rac/borrow/borrow.h>
#include <rac/formats/mrp_textures.h>
#include <rac/formats/sound_bank.h>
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

borrow::Id texture_id(const borrow::LevelDisc& disc, int level, int kind, std::size_t i) {
    return {disc.game(), level, borrow::What::kTexture, static_cast<TextureKind>(kind), 0, static_cast<std::uint32_t>(i)};
}

int list_sounds(const borrow::LevelDisc& disc, int level) {
    int bad = 0;
    for (int n = 0; n < borrow::LevelDisc::kBanks; ++n) {
        std::vector<std::uint8_t> file;
        formats::SoundBank bank;
        std::string error;
        if (!disc.read_bank(level, n, file, error) || (!file.empty() && !formats::read_sound_bank(file, bank, error))) {
            std::fprintf(stderr, "%s\n", error.c_str());
            ++bad;
            continue;
        }
        for (std::size_t i = 0; i < bank.samples.size(); ++i) {
            const formats::SoundSample& s = bank.samples[i];
            const formats::Vag v = formats::take(bank, s);
            const bool loops = v.adpcm.size() >= 16 && (v.adpcm[v.adpcm.size() - 15] & 2) != 0;
            const std::string id = borrow::to_string({disc.game(), level, borrow::What::kSound, TextureKind::Moby, n, static_cast<std::uint32_t>(i)});
            std::printf("%-32s %6u Hz %6.2f s%s  %s  sounds", id.c_str(), s.rate, s.size / 16 * 28.0 / s.rate, loops ? " loop" : "     ", borrow::print(v).c_str());
            for (const std::uint16_t c : s.sounds) std::printf(" %u", c);
            std::printf("\n");
        }
    }
    return bad == 0 ? 0 : 1;
}

int list(const borrow::LevelDisc& disc, int level, const char* only) {
    if (only != nullptr && std::strcmp(only, "sound") == 0) return list_sounds(disc, level);
    formats::LevelCore core;
    std::string error;
    if (!disc.read_core(level, core, error)) return std::fprintf(stderr, "%s\n", error.c_str()), 1;
    for (int k = 0; k < static_cast<int>(TextureKind::Count); ++k) {
        const auto kind = static_cast<TextureKind>(k);
        if (only != nullptr && std::strcmp(only, formats::texture_kind_name(kind)) != 0) continue;
        for (std::size_t i = 0; i < core.textures[static_cast<std::size_t>(k)].size(); ++i) {
            const std::string id = borrow::to_string(texture_id(disc, level, k, i));
            formats::Texture t;
            if (!decode(core, kind, i, t, error)) std::printf("%-32s %s\n", id.c_str(), error.c_str());
            else if (t.mips.empty()) std::printf("%-32s %4u x %-4u (its texels are in another level)\n", id.c_str(), t.width, t.height);
            else std::printf("%-32s %4u x %-4u mips %zu  %s\n", id.c_str(), t.width, t.height, t.mips.size(), borrow::print(t).c_str());
        }
    }
    return only == nullptr ? list_sounds(disc, level) : 0;
}

// A texture with fewer mips than its record says: the first one missing, and what gs_ram's table has at its page. `ours` false when the
// table has a picture of another size there: what the disc sends to the GS at that page is not this mip, so there is none to read (three
// textures of the real discs, all 64 x 64 with an 8 x 8 where their 16 x 16 would be)
std::string lacking(const formats::LevelCore& core, const formats::TextureRecord& r, const formats::Texture& t, bool& ours) {
    ours = true;
    std::string s = std::to_string(r.width) + " x " + std::to_string(r.height) + ", " + std::to_string(t.mips.size()) + " mips of " + std::to_string(r.levels);
    if (t.mips.size() < 2) return s + "\n";
    const std::size_t page = t.mips.size() == 2 ? r.mip2 : r.word3_hi;
    s += "; the next at page " + std::to_string(page) + ", where the table has";
    bool any = false;
    for (const formats::GsRamEntry& e : core.gs_ram_table)
        if (e.offset == page * 256) any = true, ours = false, s += " " + std::to_string(e.width) + " x " + std::to_string(e.height) + " (format " + std::to_string(e.psm) + ")";
    return s + (any ? ": not on this disc, left out\n" : " nothing: WRONG\n");
}

// A level's banks, a word on each. False: one is wrong
bool check_sounds(const borrow::LevelDisc& disc, int level, std::string& lines) {
    bool good = true;
    std::printf(" sounds");
    for (int n = 0; n < borrow::LevelDisc::kBanks; ++n) {
        std::vector<std::uint8_t> file;
        formats::SoundBank bank;
        std::string error;
        if (!disc.read_bank(level, n, file, error) || (!file.empty() && !formats::read_sound_bank(file, bank, error))) {
            lines += "  " + error + "\n";
            std::printf(" WRONG");
            good = false;
            if (disc.game() == games::Game::kDeadlocked) break;  // (the same for each)
            continue;
        }
        if (file.empty()) continue;
        std::printf("%s %zu of %u", n == 0 ? "" : " +", bank.samples.size(), bank.sounds);
        if (bank.lost != 0) {
            std::printf(" (%u TONES LOST)", bank.lost);
            good = false;
        }
    }
    return good;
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
        std::string lines;  // (each one that is wrong)
        for (int k = 0; k < static_cast<int>(TextureKind::Count); ++k) {
            std::size_t good = 0, elsewhere = 0, wrong = 0, fewer = 0, absent = 0;
            const auto& table = core.textures[static_cast<std::size_t>(k)];
            for (std::size_t i = 0; i < table.size(); ++i) {
                formats::Texture t;
                if (!decode(core, static_cast<TextureKind>(k), i, t, error)) {
                    ++wrong;
                    lines += "  " + borrow::to_string(texture_id(disc, level, k, i)) + ": " + error + "\n";
                } else {
                    ++(t.mips.empty() ? elsewhere : good);
                    if (k < static_cast<int>(TextureKind::Particle) && !t.mips.empty() && t.mips.size() != table[i].levels) {
                        bool ours = true;
                        lines += "  " + borrow::to_string(texture_id(disc, level, k, i)) + ": " + lacking(core, table[i], t, ours);
                        ++(ours ? fewer : absent);
                    }
                }
            }
            std::printf(" %s %zu", formats::texture_kind_name(static_cast<TextureKind>(k)), good);
            if (elsewhere != 0) std::printf(" (%zu elsewhere)", elsewhere);
            if (wrong != 0) std::printf(" (%zu WRONG)", wrong);
            if (absent != 0) std::printf(" (%zu with a mip the disc does not have)", absent);
            if (fewer != 0) std::printf(" (%zu WITHOUT ALL THEIR MIPS)", fewer);
            bad += wrong != 0 || fewer != 0;
        }
        bad += !check_sounds(disc, level, lines);
        if (folder != nullptr) {
            const std::string file = std::string(folder) + "/level" + std::to_string(level) + "/textures.mrpt";
            std::vector<formats::Texture> theirs;
            const auto& table = core.textures[static_cast<std::size_t>(TextureKind::Moby)];
            if (!formats::read_textures(file, theirs, error)) {
                std::printf("  %s", error.c_str());
                ++bad;
            } else {
                std::size_t same = 0, compared = 0, other = 0;
                std::string unlike;
                for (const formats::Texture& o : theirs) {
                    formats::Texture t;
                    if (o.index >= table.size() || o.mips.empty() || !decode(core, TextureKind::Moby, o.index, t, error) || t.mips.empty()) continue;
                    ++compared;
                    const std::size_t n = std::min(t.mips.size(), o.mips.size());
                    const bool equal = t.width == o.width && t.height == o.height && t.palette == o.palette && std::equal(t.mips.begin(), t.mips.begin() + static_cast<std::ptrdiff_t>(n), o.mips.begin());
                    same += equal;
                    if (!equal) unlike += " " + std::to_string(o.index);
                    other += t.mips.size() != o.mips.size();
                }
                std::printf("  against the setup's: %zu of %zu the same, %zu with another number of mips", same, compared, other);
                if (!unlike.empty()) std::printf("; UNLIKE:%s", unlike.c_str());
                bad += same != compared || compared == 0;
            }
        }
        std::printf("\n%s", lines.c_str());
    }
    std::printf(bad == 0 ? "all read\n" : "%d WRONG\n", bad);
    return bad == 0 ? 0 : 1;
}

// 16 bits, one channel, the loop once
std::vector<std::uint8_t> wav_bytes(const formats::Vag& v) {
    const std::vector<std::int16_t> samples = formats::decode_adpcm(v.adpcm);
    std::vector<std::uint8_t> b;
    const auto put = [&](std::uint32_t x, int bytes) {
        for (int i = 0; i < bytes; ++i) b.push_back(static_cast<std::uint8_t>(x >> (8 * i)));
    };
    const auto name = [&](const char* four) { b.insert(b.end(), four, four + 4); };
    const auto size = static_cast<std::uint32_t>(samples.size() * 2);
    name("RIFF"), put(36 + size, 4), name("WAVE"), name("fmt "), put(16, 4), put(1, 2), put(1, 2), put(v.rate, 4), put(v.rate * 2, 4), put(2, 2), put(16, 2);
    name("data"), put(size, 4);
    for (const std::int16_t x : samples) put(static_cast<std::uint16_t>(x), 2);
    return b;
}

int get(const char* text, const char* file) {
    const auto id = borrow::parse_id(text);
    if (!id) return std::fprintf(stderr, "%s is not <game>:<level>:texture:<kind>.<number> or <game>:<level>:sound:<bank>.<number>\n", text), 2;
    borrow::Store store({});
    const auto a = store.get({{text, {*id}, "", false}});
    std::string error;
    if (!a[0]) return std::fprintf(stderr, "%s\n", a[0].said.c_str()), 1;
    if (id->what == borrow::What::kSound) {
        const std::filesystem::path path = file;
        const std::vector<std::uint8_t> b = path.extension() == ".wav" ? wav_bytes(a[0].sound) : formats::vag_bytes(a[0].sound);
        if (!platform::write_file_replace(path, b.data(), b.size())) return std::fprintf(stderr, "%s could not be written\n", file), 1;
        std::printf("%s  %s\n", borrow::print(a[0].sound).c_str(), file);
        return 0;
    }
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
    std::fprintf(stderr, "rac-borrow games | levels <game> | list <game> <level> [kind] | get <id> <file> | check <game> [folder]\n");
    return 2;
}
