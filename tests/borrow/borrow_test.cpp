// tests/borrow/borrow_test.cpp: rac::borrow (borrow.h, level_disc.h) on discs of the four games made here: the same texture on each,
// where and how that game keeps it. borrow_test <scratch dir>
#include <rac/borrow/borrow.h>
#include <rac/formats/mrp_textures.h>
#include <rac/formats/sound_bank.h>
#include <rac/platform/platform.h>

#include "made_disc.h"

#include <cstdio>
#include <fstream>
#include <map>
#include <span>

namespace fs = std::filesystem;
namespace borrow = rac::borrow;
namespace formats = rac::formats;
namespace games = rac::games;
using borrow::Why;
using formats::TextureKind;
using games::Game;
using made::Bytes;
using made::put32;

namespace {

int g_failed = 0;
void check(bool ok, const std::string& what) {
    std::printf("[borrow] %s: %s\n", what.c_str(), ok ? "ok" : "FAILED");
    if (!ok) ++g_failed;
}
std::map<std::string, fs::path> g_variables;
std::optional<fs::path> variable(const char* name) {
    const auto it = g_variables.find(name);
    return it == g_variables.end() ? std::nullopt : std::optional(it->second);
}

constexpr std::size_t kW = 64, kH = 32;

// The picture `seed` as it is seen: rows of texels
Bytes picture(std::size_t w, std::size_t h, unsigned seed) {
    Bytes b(w * h);
    for (std::size_t y = 0; y < h; ++y)
        for (std::size_t x = 0; x < w; ++x) b[y * w + x] = static_cast<std::uint8_t>(x * 3 + y * 7 + seed);
    return b;
}
// ... as a file keeps it: where each texel lies is asked of in_rows itself (tests/formats/texels.cpp checks that)
Bytes stored(const Bytes& rows, std::size_t w, std::size_t h, formats::TexelOrder order) {
    Bytes low(w * h), high(w * h), out(w * h);
    for (std::size_t i = 0; i < w * h; ++i) {
        low[i] = static_cast<std::uint8_t>(i);
        high[i] = static_cast<std::uint8_t>(i >> 8);
    }
    const Bytes l = formats::in_rows(low.data(), w, h, order), u = formats::in_rows(high.data(), w, h, order);
    for (std::size_t i = 0; i < w * h; ++i) out[l[i] | std::size_t{u[i]} << 8] = rows[i];
    return out;
}
// A WAD stream of literals alone (`b` a multiple of 256 long)
Bytes packed(const Bytes& b) {
    Bytes out(16);
    std::memcpy(out.data(), "WAD", 3);
    for (std::size_t i = 0; i < b.size(); i += 256) {
        out.push_back(0);
        out.push_back(256 - 18);
        out.insert(out.end(), b.begin() + static_cast<std::ptrdiff_t>(i), b.begin() + static_cast<std::ptrdiff_t>(i + 256));
    }
    const auto n = static_cast<std::uint32_t>(out.size());
    std::memcpy(&out[3], &n, 4);
    return out;
}

// A level's data file: a head of pairs, then the index, gs_ram (a palette, the third and fourth mips) and core_data (the texels), at that game's pairs.
// Its moby textures: 0 the picture with three mips, 1 one whose texels are in another level, 2 one whose record is wrong,
// 3 the picture with four, as many of the first game's have, 4 the same with a fourth mip gs_ram's table does not list
Bytes level_file(std::uint32_t index_pair, std::uint32_t gs_pair, std::uint32_t data_pair, unsigned seed, formats::TexelOrder order) {
    Bytes data;
    for (const auto& [w, h] : {std::pair(kW, kH), std::pair(kW / 2, kH / 2)}) {
        const Bytes m = stored(picture(w, h, seed), w, h, order);
        data.insert(data.end(), m.begin(), m.end());
    }
    data.resize((data.size() + 255) & ~std::size_t{255});
    const Bytes wad = packed(data);
    Bytes gs(1024);
    for (std::uint32_t i = 0; i < 256; ++i) put32(gs, 4 * i, 0x80000000u | i * 0x010203u | seed);
    const Bytes mip2 = picture(kW / 4, kH / 4, seed);
    gs.insert(gs.end(), mip2.begin(), mip2.end());
    gs.resize(1024 + 256);
    const Bytes mip3 = picture(kW / 8, kH / 8, seed);
    gs.insert(gs.end(), mip3.begin(), mip3.end());
    gs.resize(1024 + 512);
    gs.insert(gs.end(), mip3.begin(), mip3.end());
    Bytes index(0x150);
    put32(index, 0x00, 2);  // gs_ram's table: the two mips
    put32(index, 0x04, 0xc0);
    put32(index, 0xc0, 0x13);
    put32(index, 0xc4, kW / 4 | (kH / 4) << 16);
    put32(index, 0xc8, 1024);
    put32(index, 0xd0, 0x13);
    put32(index, 0xd4, kW / 8 | (kH / 8) << 16);
    put32(index, 0xd8, 1024 + 256);
    put32(index, 0x38, 5);  // the moby textures: texels, size, mips (and the palette's page, 0), the later mips' pages
    put32(index, 0x3c, 0xe0);
    const auto texture = [&](std::size_t i, std::uint32_t texels, std::uint32_t mips, std::uint32_t pages) {
        const std::size_t at = 0xe0 + 16 * i;
        put32(index, at, texels);
        put32(index, at + 4, kW | kH << 16);
        put32(index, at + 8, mips);
        put32(index, at + 12, pages);
    };
    texture(0, 0, 3, 0xffff0004);
    texture(1, 0, 0, 0xffffffff);
    texture(2, 0x7fffff00, 1, 0xffffffff);
    texture(3, 0, 4, 0x00050004);
    texture(4, 0, 4, 0x00060004);
    put32(index, 0x88, static_cast<std::uint32_t>(wad.size()));
    put32(index, 0x8c, static_cast<std::uint32_t>(data.size()));
    Bytes file(0x80);
    const auto add = [&](std::uint32_t pair, const Bytes& b) {
        put32(file, 8 * std::size_t{pair}, static_cast<std::uint32_t>(file.size()));
        put32(file, 8 * std::size_t{pair} + 4, static_cast<std::uint32_t>(b.size()));
        file.insert(file.end(), b.begin(), b.end());
        file.resize((file.size() + 15) & ~std::size_t{15});
    };
    add(index_pair, index);
    add(gs_pair, gs);
    add(data_pair, wad);
    file.resize((file.size() + made::kSector - 1) / made::kSector * made::kSector);
    return file;
}

// ---- sounds. Blocks of the SPU2's: `n` of them, the last one ending the sample (and going back to the first, `loops`)
Bytes blocks(std::size_t n, unsigned seed, bool loops) {
    Bytes b(16 * n);
    for (std::size_t i = 0; i < n; ++i) {
        b[16 * i] = static_cast<std::uint8_t>((i % 5) << 4 | 6);
        for (std::size_t k = 2; k < 16; ++k) b[16 * i + k] = static_cast<std::uint8_t>(i * 31 + k * 17 + seed);
    }
    if (loops) b[1] = 4;
    b[16 * n - 15] = loops ? 3 : 1;
    return b;
}
void put16(Bytes& b, std::size_t at, std::uint32_t v) {
    b[at] = static_cast<std::uint8_t>(v);
    b[at + 1] = static_cast<std::uint8_t>(v >> 8);
}
// A bank of version 1 (the first two games) or later: samples of 3 blocks at 0 (loops) and of 2 at 0x30. Its sounds: 0 plays the second one
// after a step that is no tone, 1 the first, 2 both, 3 nothing. The note of the first is 60 (44100 Hz), of the second -72 (24000)
Bytes bank_file(std::uint32_t version, unsigned seed) {
    struct Step {
        int tone;  // -1: none
    };
    const std::vector<std::vector<Step>> sounds{{{-1}, {1}}, {{0}}, {{0}, {1}}, {}};
    const std::size_t step = version == 1 ? 0x28 : 8, first = 0x40 + 12 * sounds.size(), tones = first + 5 * step;
    Bytes b(tones + (version == 1 ? 0 : 2 * 0x18));
    std::memcpy(b.data(), "SBlk", 4);
    put32(b, 4, version);
    put16(b, 0x16, static_cast<std::uint32_t>(sounds.size()));
    put16(b, 0x18, 5);
    put16(b, 0x1a, 2);
    put32(b, 0x1c, 0x40);
    put32(b, 0x20, static_cast<std::uint32_t>(first));
    if (version != 1) put32(b, 0x34, static_cast<std::uint32_t>(tones));
    const auto tone = [&](std::size_t at, int which) {
        b[at + 1] = 127;
        b[at + 2] = static_cast<std::uint8_t>(which == 0 ? 60 : -72);
        b[at + 7] = 127;
        put16(b, at + 10, 0x80ff);
        put16(b, at + 12, which == 0 ? 0x1fc0 : 0x1fc1);
        put32(b, at + 16, which == 0 ? 0 : 0x30);
    };
    if (version != 1) tone(tones, 0), tone(tones + 0x18, 1);
    std::size_t n = 0;
    for (std::size_t s = 0; s < sounds.size(); ++s) {
        const std::size_t row = 0x40 + 12 * s;
        b[row] = 127;
        b[row + 4] = static_cast<std::uint8_t>(sounds[s].size());
        put32(b, row + 8, static_cast<std::uint32_t>(n * step));
        for (const Step& x : sounds[s]) {
            const std::size_t at = first + step * n++;
            const std::uint32_t kind = x.tone < 0 ? 20 : x.tone == 0 ? 1 : 9;
            if (version == 1) {
                put32(b, at, kind);
                if (x.tone >= 0) tone(at + 8, x.tone);
            } else {
                put32(b, at, kind << 24 | (x.tone < 0 ? 0 : static_cast<std::uint32_t>(x.tone) * 0x18));
            }
        }
    }
    Bytes wave = blocks(3, seed, true);
    const Bytes other = blocks(2, seed + 1, false);
    wave.insert(wave.end(), other.begin(), other.end());
    Bytes file(0x18);
    put32(file, 0, 1);
    put32(file, 4, 2);
    put32(file, 8, 0x18);
    put32(file, 12, static_cast<std::uint32_t>(b.size()));
    put32(file, 16, static_cast<std::uint32_t>(0x18 + b.size()));
    put32(file, 20, static_cast<std::uint32_t>(wave.size()));
    file.insert(file.end(), b.begin(), b.end());
    file.insert(file.end(), wave.begin(), wave.end());
    return file;
}
bool is_sound(const formats::Vag& v, unsigned seed) {
    return v.rate == 44100 && v.adsr1 == 0x80ff && v.adsr2 == 0x1fc0 && v.adpcm == blocks(3, seed, true);
}

constexpr int kLevel = 5;
constexpr std::size_t kHead = 2000, kData = 2010, kBank = 1990;  // sectors
struct Made {
    Game game;
    const char* boot;
    const char* iso;  // its variable
};
constexpr Made kMade[] = {{Game::kRac1, "SCUS_971.99", "RAC1_ISO"}, {Game::kRac2, "SCUS_972.68", "RAC2_ISO"}, {Game::kRac3, "SCUS_973.53", "RAC3_ISO"}, {Game::kDeadlocked, "SCUS_974.65", "DL_ISO"}};

// `row`: where the first game's table of contents has the level (its own place by default)
made::Disc disc_of(Game g, unsigned seed, std::size_t row = 0x28c8 + 8 * kLevel, const char* version = "1.00") {
    made::Disc d(kMade[static_cast<std::size_t>(g) - 1].boot, version);
    Bytes toc(6 * made::kSector), head;
    if (g == Game::kRac1) {
        Bytes file = level_file(2, 3, 10, seed, formats::TexelOrder::Rows);
        const Bytes bank = bank_file(1, seed);
        put32(file, 8, static_cast<std::uint32_t>(file.size()));
        put32(file, 12, static_cast<std::uint32_t>(bank.size()));
        file.insert(file.end(), bank.begin(), bank.end());
        file.resize((file.size() + made::kSector - 1) / made::kSector * made::kSector);
        put32(toc, 0, 1);
        put32(toc, 4, static_cast<std::uint32_t>(toc.size()));
        put32(toc, 0x100, 16);  // (another file's row)
        put32(toc, row, kHead);
        head.resize(0x2434);
        put32(head, 0, kLevel);
        put32(head, 4, 0x2434);
        put32(head, 8, kData);
        put32(head, 12, static_cast<std::uint32_t>(file.size() / made::kSector));
        d.put(1500, toc);
        d.put(kHead, head);
        d.put(kData, file);
    } else if (g == Game::kRac2) {
        const Bytes file = level_file(1, 2, 9, seed, formats::TexelOrder::Rows);
        head.resize(made::kSector);
        put32(head, 0, 0x60);
        put32(head, 0x10, 1);
        put32(head, 0x14, static_cast<std::uint32_t>(file.size() / made::kSector));
        const auto sectors = static_cast<std::uint32_t>(file.size() / made::kSector);
        head.insert(head.end(), file.begin(), file.end());
        put32(head, 0x18, 1 + sectors);  // its sounds, and its second chunk's
        put32(head, 0x1c, 1);
        put32(head, 0x50, 2 + sectors);
        put32(head, 0x54, 1);
        for (const unsigned more : {0u, 100u}) {
            Bytes bank = bank_file(1, seed + more);
            bank.resize(made::kSector);
            head.insert(head.end(), bank.begin(), bank.end());
        }
        d.put_file(kHead, head, "LEVEL" + std::to_string(kLevel) + ".WAD");
        d.put_file(kHead - 1, Bytes(4), "LEVELS.TXT");
    } else {
        const bool third = g == Game::kRac3;
        const Bytes file = third ? level_file(1, 2, 9, seed, formats::TexelOrder::Rows) : level_file(2, 3, 10, seed, formats::TexelOrder::Blocks);
        const std::uint32_t length = third ? 0x60 : 0xc68;
        toc.assign(third ? 0x8000 : 0x1a * made::kSector, 0);
        put32(toc, (third ? 0x7400 : 0xc430) + 0x18 * kLevel + 8, kHead);
        head.resize(length);
        put32(head, 0, length);
        put32(head, 4, kData - 3);
        put32(head, third ? 0x10 : 0x18, 3);
        put32(head, third ? 0x14 : 0x1c, static_cast<std::uint32_t>(file.size() / made::kSector));
        if (third) {
            Bytes bank = bank_file(3, seed);
            bank.resize(made::kSector);
            put32(head, 4, kBank - 3);  // (its files count from here)
            put32(head, 0x10, kData - kBank + 3);
            put32(head, 0x18, 3);
            put32(head, 0x1c, 1);
            d.put(kBank, bank);
        }
        if (!third) {  // (the level's, and its third mission's)
            put32(head, 0x20, 100);
            put32(head, 0x24, 1);
            put32(head, 0x870, 101);
            put32(head, 0x874, 1);
            d.put(kData - 3 + 100, bank_file(3, seed));
            Bytes bank = bank_file(3, seed + 100);
            bank.resize(made::kSector);
            d.put(kData - 3 + 101, bank);
        }
        d.put(1001, toc);
        d.put(kHead, head);
        d.put(kData, file);
    }
    return d;
}

bool is_picture(const formats::Texture& t, unsigned seed) {
    return t.width == kW && t.height == kH && t.mips.size() == 3 && t.mips[0] == picture(kW, kH, seed) && t.mips[1] == picture(kW / 2, kH / 2, seed) &&
           t.mips[2] == picture(kW / 4, kH / 4, seed) && t.palette[1] == (0x80010203u | seed);
}
borrow::Want want(const std::string& name, std::initializer_list<const char*> from, const std::string& is = "") {
    borrow::Want w{name, {}, is, false};
    for (const char* f : from) w.from.push_back(borrow::parse_id(f).value());
    return w;
}
std::size_t files_in(const fs::path& dir) {
    std::size_t n = 0;
    if (fs::is_directory(dir))
        for (const auto& e : fs::recursive_directory_iterator(dir)) n += e.is_regular_file();
    return n;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const fs::path top = fs::absolute(argv[1]) / fs::path(u8"Società");
    fs::remove_all(top);
    fs::create_directories(top);

    // ---- ids and wants
    const auto id = borrow::parse_id("rac2:5:texture:moby.12");
    check(id && id->game == Game::kRac2 && id->level == 5 && id->kind == TextureKind::Moby && id->number == 12 && borrow::to_string(*id) == "rac2:5:texture:moby.12", "an id read and written");
    const auto sound = borrow::parse_id("rac1:3:sound:chunk1.7");
    check(sound && sound->what == borrow::What::kSound && sound->bank == 2 && sound->number == 7 && borrow::to_string(*sound) == "rac1:3:sound:chunk1.7", "a sound's id");
    bool refused = true;
    for (const char* bad : {"", "rac2", "rac5:5:texture:moby.1", "rac2:x:texture:moby.1", "rac2:-1:texture:moby.1", "rac2:05:texture:moby.1", "rac2:1000:texture:moby.1", "rac2:5:class:moby.1", "rac2:5:texture:moby",
                            "rac2:5:texture:moby.", "rac2:5:texture:hero.1", "rac2:5:texture:moby.99999999999", "rac2:5:texture:moby.1:2", "rac2:5:texture:../moby.1", "rac2:5:texture:moby.1/..", "rac2:5:sound:moby.1", "rac2:5:sound:chunk3.1", "dl:5:sound:mission128.1", "dl:5:sound:mission02.1", "rac2:5:sound:bank", "rac2:5:texture:bank.1"})
        if (borrow::parse_id(bad)) refused = false, std::printf("  taken: %s\n", bad);
    check(refused, "what is no id refused");
    std::vector<borrow::Want> wants;
    std::string error;
    check(borrow::read_wants(R"({"name": "a mod"})", wants, error) && wants.empty(), "a mod that borrows nothing");
    const std::string print32(32, 'a');
    check(borrow::read_wants(R"({"borrows": {"sign": {"from": ["rac2:5:texture:moby.12", "dl:3:texture:tie.0"], "is": ")" + print32 + R"("}, "wall": {"from": ["rac3:1:texture:tfrag.7"], "required": true}}})", wants, error) &&
              wants.size() == 2 && wants[0].name == "sign" && wants[0].from.size() == 2 && wants[0].from[1].game == Game::kDeadlocked && wants[0].is == print32 && !wants[0].required && wants[1].required,
          "a mod's wants");
    refused = true;
    for (const char* bad : {"no", "[]", R"({"borrows": []})", R"({"borrows": {"a": {}}})", R"({"borrows": {"a": {"from": []}}})", R"({"borrows": {"a": {"from": ["rac2"]}}})",
                            R"({"borrows": {"a": {"from": [5]}}})", R"({"borrows": {"a": {"from": ["rac2:5:texture:moby.1"], "is": "ABC"}}})",
                            R"({"borrows": {"a": {"from": ["rac2:5:texture:moby.1"], "required": 1}}})", R"({"borrows": {"": {"from": ["rac2:5:texture:moby.1"]}}})",
                            R"({"borrows": {"a": {"from": ["rac2:5:texture:moby.1"]}, "a": {"from": ["rac2:5:texture:moby.1"]}}})"}) {
        error.clear();
        if (borrow::read_wants(bad, wants, error) || error.empty() || !wants.empty()) refused = false, std::printf("  taken: %s\n", bad);
    }
    check(refused, "wants written wrong refused, with why");

    // ---- each game's disc
    std::string print;
    for (const Made& m : kMade) {
        const std::string name = games::title(m.game);
        made::Disc d = disc_of(m.game, 1);
        borrow::LevelDisc disc;
        formats::LevelCore core;
        formats::Texture t;
        const bool open = disc.open(m.game, std::as_bytes(std::span(d.bytes())), error);
        check(open && disc.levels() == std::vector<int>{kLevel}, name + ": its levels" + (open ? "" : " (" + error + ")"));
        const bool read = disc.read_core(kLevel, core, error);
        check(read && core.textures[1].size() == 5, name + ": a level's core" + (read ? "" : " (" + error + ")"));
        check(read && formats::decode_texture(core, core.textures[1][0], t, error) && is_picture(t, 1), name + ": its texture, three mips");
        if (print.empty()) print = borrow::print(t);
        formats::Texture four;
        check(read && formats::decode_texture(core, core.textures[1][3], four, error) && four.mips.size() == 4 && four.mips[2] == t.mips[2] && four.mips[3] == picture(kW / 8, kH / 8, 1),
              name + ": one with four mips");
        check(read && formats::decode_texture(core, core.textures[1][4], four, error) && four.mips.size() == (m.game == Game::kRac1 ? 4u : 3u) &&
                  (m.game != Game::kRac1 || four.mips[3] == picture(kW / 8, kH / 8, 1)),
              name + ": a mip the table does not list" + (m.game == Game::kRac1 ? ", read at its page" : ", left out"));
        Bytes sounds;
        formats::SoundBank bank;
        {
            const bool there = disc.read_bank(kLevel, 0, sounds, error) && formats::read_sound_bank(sounds, bank, error);
            check(there && bank.version == (m.game >= Game::kRac3 ? 3u : 1u) && bank.sounds == 4 && bank.lost == 0 && bank.samples.size() == 2 && is_sound(formats::take(bank, bank.samples[0]), 1) &&
                      bank.samples[0].sounds == std::vector<std::uint16_t>{1, 2} && bank.samples[1].sounds == std::vector<std::uint16_t>{0, 2} && bank.samples[1].rate == 24000 &&
                      formats::take(bank, bank.samples[1]).adpcm == blocks(2, 2, false),
                  name + ": its sounds" + (there ? "" : " (" + error + ")"));
            check(disc.read_bank(kLevel, 1, sounds, error) && sounds.empty(), name + ": a chunk with none");
            check(disc.read_bank(kLevel, 2, sounds, error) && sounds.empty() == (m.game != Game::kRac2), name + ": a chunk's");
            check(disc.read_bank(kLevel, borrow::LevelDisc::kMissionBanks + 2, sounds, error) && sounds.empty() == (m.game != Game::kDeadlocked), name + ": a mission's");
            check(!disc.read_bank(kLevel + 1, 0, sounds, error) && !disc.read_bank(kLevel, borrow::LevelDisc::kBanks, sounds, error), name + ": sounds it does not have");
        }
        t.index = 40;
        check(borrow::print(t) == print, name + ": the same print as the other games' copies, whatever its number");
        check(!disc.read_core(kLevel + 1, core, error) && error.find("not on this disc") != std::string::npos, name + ": a level it does not have");

        // damaged: cut anywhere, and words of its tables and heads changed: refused or read, never past the end (the sanitizers see)
        const Bytes whole = d.bytes();
        const auto use = [&](const Bytes& b) {
            borrow::LevelDisc x;
            formats::LevelCore c;
            if (!x.open(m.game, std::as_bytes(std::span(b)), error)) return;
            for (const int l : x.levels()) {
                if (x.read_core(l, c, error))
                    for (const auto& r : c.textures[1]) formats::decode_texture(c, r, t, error);
                for (int n = 0; n < borrow::LevelDisc::kBanks; ++n)
                    if (x.read_bank(l, n, sounds, error)) formats::read_sound_bank(sounds, bank, error);
            }
        };
        for (std::size_t n = 0; n < whole.size(); n += 40 * made::kSector + 77) use(Bytes(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n)));
        const std::size_t file = (m.game == Game::kRac2 ? kHead + 1 : kData) * made::kSector;
        Bytes b = whole;
        for (const auto& [from, size] : {std::pair(kHead * made::kSector, std::size_t{0x20}), std::pair(file, std::size_t{0x1c0}), std::pair(1500 * made::kSector + 0x28c8, std::size_t{0x40})})
            for (std::size_t at = from; at < from + size && at + 4 <= b.size(); at += 4)
                for (const std::uint32_t v : {0u, 1u, 0x7fffffffu, 0x80000000u, 0xfffffff0u, 0xffffffffu}) {
                    std::uint32_t was;
                    std::memcpy(&was, &b[at], 4);
                    put32(b, at, v);
                    use(b);
                    put32(b, at, was);
                }
        check(b == whole, name + ": damaged discs");
        d.save(top / (std::string(games::id(m.game)) + ".iso"));
    }
    {
        borrow::LevelDisc disc;
        made::Disc d = disc_of(Game::kRac1, 1, 0x1000);
        check(disc.open(Game::kRac1, std::as_bytes(std::span(d.bytes())), error) && disc.levels() == std::vector<int>{kLevel}, "the first game's levels, their table elsewhere");
    }

    // ---- a bank and a sample
    for (const std::uint32_t version : {1u, 2u, 3u}) {
        const Bytes whole = bank_file(version, 3);
        const std::string name = "a bank of version " + std::to_string(version);
        formats::SoundBank bank;
        check(formats::sound_bank_size(whole) == whole.size() && formats::sound_bank_size(Bytes(whole.size())) == 0, name + ": its length");
        bool fine = true;
        const auto use = [&](const Bytes& b) {
            if (!formats::read_sound_bank(b, bank, error)) return void(fine = fine && bank.samples.empty() && bank.blocks.empty());
            for (const auto& s : bank.samples) fine = fine && formats::take(bank, s).adpcm.size() == s.size && s.size >= 16 && s.rate != 0;
        };
        for (std::size_t n = 0; n < whole.size(); ++n) {
            const Bytes cut(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n));
            fine = fine && !formats::read_sound_bank(cut, bank, error);
        }
        Bytes b = whole;
        for (std::size_t at = 0; at + 4 <= b.size(); at += 2)
            for (const std::uint32_t v : {0u, 1u, 0x7fu, 0xffu, 0x7fffffffu, 0x80000000u, 0xfffffff0u, 0xffffffffu}) {
                std::uint32_t was;
                std::memcpy(&was, &b[at], 4);
                put32(b, at, v);
                use(b);
                put32(b, at, was);
            }
        check(fine && b == whole, name + ": damaged");
        b[b.size() - 15] = 0;  // (the second sample's last block)
        check(formats::read_sound_bank(b, bank, error) && bank.samples.size() == 1 && bank.lost == 2, name + ": a sample that never ends is left out, and counted");
    }
    {
        const formats::Vag v{44100, 0x80ff, 0x1fc0, blocks(3, 1, true)};
        formats::Vag back;
        Bytes file = formats::vag_bytes(v);
        check(file.size() == 0x30 + 48 && std::memcmp(file.data(), "VAGp", 4) == 0 && file[0x0f] == 48 && file[0x12] == 0xac && file[0x13] == 0x44 && formats::read_vag(file, back) && is_sound(back, 1),
              "a sample as a VAG file");
        file.pop_back();
        check(!formats::read_vag(file, back) && !formats::read_vag(Bytes(0x30), back) && !formats::read_vag({}, back), "what is no VAG file refused");
        // a block by hand: shift 8, the first filter (60/64 of the sample before): 1 and -1 at 16 each
        Bytes one(32);
        one[0] = 0x18;
        one[2] = 0xf1;
        one[17] = 3;
        std::ptrdiff_t loop = 0;
        const auto samples = formats::decode_adpcm(one, &loop);
        check(samples.size() == 56 && samples[0] == 16 && samples[1] == -1 && samples[2] == -1 && loop == 0, "a block decoded");
        check(formats::decode_adpcm(blocks(2, 1, false), &loop).size() == 56 && loop == -1, "a sample that plays once");
    }

    // ---- the store
    const fs::path cache = top / "borrowed";
    const auto home = [&] {
        games::Places p;
        p.home = top / "home";
        p.config = top / "home" / "config";
        p.data = top / "home" / "data";
        p.working = top / "home" / "playing";
        p.variable = &variable;
        return p;
    };
    for (const Made& m : kMade) g_variables[m.iso] = "none";
    borrow::Store store(cache, home());
    auto a = store.get({want("sign", {"rac2:5:texture:moby.0", "rac3:5:texture:moby.0"})});
    check(a.size() == 1 && !a[0] && a[0].name == "sign" && a[0].why == Why::kNoGame && a[0].said == "Needs Going Commando or Up Your Arsenal", "none of the games there");
    check(files_in(top / "borrowed") == 0 && !fs::exists(cache), "nothing made then");
    for (const Made& m : kMade) g_variables[m.iso] = top / (std::string(games::id(m.game)) + ".iso");

    const std::vector<borrow::Want> four{want("d", {"dl:5:texture:moby.0"}, print), want("a", {"rac1:5:texture:moby.0"}, print), want("c", {"rac3:5:texture:moby.0"}, print),
                                         want("b", {"rac2:5:texture:moby.0"}, print), want("a2", {"rac1:5:texture:moby.0"})};
    a = store.get(four);
    bool ok = a.size() == 5;
    for (std::size_t i = 0; i < a.size(); ++i) ok = ok && a[i] && a[i].name == four[i].name && a[i].id == four[i].from[0] && is_picture(a[i].texture, 1);
    check(ok && store.levels_read() == 4, "one from each game, in the order asked, a level read once");
    check(files_in(cache) == 4, "each kept");
    a = store.get(four);
    ok = a.size() == 5;
    for (const auto& x : a) ok = ok && x && is_picture(x.texture, 1);
    check(ok && store.levels_read() == 4, "the next time from the cache, no level read");

    a = store.get({want("other number", {"rac2:5:texture:moby.7"}), want("other level", {"rac2:6:texture:moby.0"}), want("elsewhere", {"rac2:5:texture:moby.1"}), want("wrong", {"rac2:5:texture:moby.2"})});
    check(a[0].why == Why::kNotOnDisc && a[1].why == Why::kNotOnDisc && a[2].why == Why::kNotOnDisc && a[0].said == "Not on this disc of Going Commando", "a number, a level, texels the disc does not have");
    check(a[3].why == Why::kUnread && a[3].said == "Going Commando's disc image could not be read", "a texture that cannot be read");
    a = store.get({want("sign", {"rac2:5:texture:moby.0"}, print32)});
    check(a[0].why == Why::kAnother && a[0].texture.mips.empty() && a[0].said == "Another version of Going Commando's disc is needed", "something else at that place: refused");
    a = store.get({want("four", {"rac1:5:texture:moby.3"})});
    std::size_t before = store.levels_read();
    a = store.get({want("four", {"rac1:5:texture:moby.3"})});
    check(a[0] && a[0].texture.mips.size() == 4 && store.levels_read() == before, "four mips through the cache");
    a = store.get({want("sign", {"rac2:5:texture:moby.7", "rac3:5:texture:moby.0"}, print)});
    check(a[0] && a[0].id.game == Game::kRac3, "the first that is there");

    // sounds: from three games, the same one; with a texture of the same level; the cache
    const std::vector<borrow::Want> cues{want("a", {"rac1:5:sound:bank.0"}), want("b", {"rac2:5:sound:bank.0"}), want("c", {"rac3:5:sound:bank.0"}), want("chunk", {"rac2:5:sound:chunk1.0"}),
                                         want("sign", {"rac2:5:texture:moby.0"}, print), want("d", {"dl:5:sound:bank.0"}), want("mission", {"dl:5:sound:mission2.0"})};
    before = store.levels_read();
    a = store.get(cues);
    check(a[0] && a[1] && a[2] && is_sound(a[0].sound, 1) && is_sound(a[1].sound, 1) && is_sound(a[2].sound, 1) && a[0].texture.mips.empty(), "a sound from three games");
    check(a[3] && is_sound(a[3].sound, 101) && a[4] && is_picture(a[4].texture, 1) && a[4].sound.adpcm.empty(), "a chunk's, and a texture beside them");
    check(a[5] && is_sound(a[5].sound, 1) && a[6] && is_sound(a[6].sound, 101), "Deadlocked's, a level's and a mission's");
    check(store.levels_read() == before + 6, "a bank read once");
    const std::string heard = borrow::print(a[0].sound);
    check(heard == borrow::print(a[1].sound) && heard == borrow::print(a[2].sound) && heard != borrow::print(a[3].sound), "the same print from each");
    before = store.levels_read();
    a = store.get(cues);
    check(a[0] && a[3] && is_sound(a[2].sound, 1) && is_sound(a[3].sound, 101) && store.levels_read() == before, "sounds from the cache");
    a = store.get({want("x", {"rac2:5:sound:bank.2"}), want("y", {"rac2:5:sound:chunk0.0"}), want("z", {"rac2:5:sound:bank.0"}, print), want("w", {"rac2:5:sound:bank.0"}, heard)});
    check(a[0].why == Why::kNotOnDisc && a[1].why == Why::kNotOnDisc && a[2].why == Why::kAnother && a[2].sound.adpcm.empty() && a[3], "sounds not there, another one, the one meant");

    fs::remove_all(cache);
    store.get(four);
    std::size_t damaged = 0;
    for (const auto& e : fs::recursive_directory_iterator(cache))
        if (e.is_regular_file()) {
            if (damaged++ % 2 == 0) fs::resize_file(e.path(), fs::file_size(e.path()) / 2);
            else std::ofstream(e.path(), std::ios::binary | std::ios::trunc) << "MRPT";
        }
    before = store.levels_read();
    a = store.get(four);
    ok = damaged == 4;
    for (const auto& x : a) ok = ok && x && is_picture(x.texture, 1);
    check(ok && store.levels_read() == before + 4, "damaged files in the cache made again");

    // another image in its place; the image moved
    disc_of(Game::kRac2, 9, 0, "1.01").save(top / "other.iso");
    fs::rename(top / "rac2.iso", top / "moved.iso");
    g_variables["RAC2_ISO"] = top / "moved.iso";
    before = store.levels_read();
    a = store.get({want("sign", {"rac2:5:texture:moby.0"})});
    check(a[0] && is_picture(a[0].texture, 1) && store.levels_read() == before, "the image moved: the cache still serves");
    g_variables["RAC2_ISO"] = top / "rac2.iso";
    a = store.get({want("sign", {"rac2:5:texture:moby.0"}, print)});
    check(!a[0], "the image gone: not there, though it was kept");

    // the same, installed: a folder its setup left the image's path in
    g_variables.clear();
    const fs::path game = top / "home" / "RAC-Native" / "rac2-native";
    fs::create_directories(game / "assets");
    const std::u8string gone = (top / "gone.iso").generic_u8string();
    std::ofstream(game / "assets" / "iso-path.txt", std::ios::binary) << std::string(gone.begin(), gone.end()) << "\n";
    a = store.get({want("sign", {"rac2:5:texture:moby.0"})});
    check(a[0].why == Why::kNoDisc && a[0].said == "Going Commando's disc image is not where it was", "installed, its image moved away");
    fs::rename(top / "other.iso", top / "gone.iso");
    a = store.get({want("sign", {"rac2:5:texture:moby.0"})});
    check(a[0] && is_picture(a[0].texture, 9), "its image back, the same store");
    std::ofstream(top / "gone.iso", std::ios::binary | std::ios::trunc) << "no disc";
    a = store.get({want("sign", {"rac2:5:texture:moby.0"})});
    check(!a[0], "its image overwritten");

    borrow::Store none({}, home());
    g_variables["RAC1_ISO"] = top / "rac1.iso";
    const std::size_t kept = files_in(top);
    a = none.get({want("sign", {"rac1:5:texture:moby.0"})});
    check(a[0] && files_in(top) == kept, "a store with no folder keeps nothing");

    std::printf("[borrow] %s\n", g_failed == 0 ? "passed" : "FAILED");
    return g_failed == 0 ? 0 : 1;
}
