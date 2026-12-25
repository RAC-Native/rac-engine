// A disc's levels (level_disc.h). The places are those of the games' own readers: rac1-native-game's src/game/boot/level_read.cpp and
// src/formats/level_file.h, rac2-native-game's src/formats/level_core.cpp, rac3-native-game's and deadlocked-native-game's
// src/formats/level_container.
#include <rac/borrow/level_disc.h>

#include <rac/content/asset_pack.h>
#include <rac/formats/wad_lz.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace rac::borrow {

using games::Game;

namespace {

using Bytes = std::vector<std::uint8_t>;
constexpr std::uint64_t kMaxFile = 128u << 20;  // (a level's data file is a fraction of this: a larger one is a damaged table)

std::uint32_t word(const Bytes& b, std::size_t at) {  // (0 past the end)
    std::uint32_t v = 0;
    if (at + 4 <= b.size()) std::memcpy(&v, b.data() + at, 4);
    return v;
}

// A table of the levels' headers
struct Table {
    std::uint32_t sector, bytes;    // the disc's table of contents
    std::uint32_t at, row, field;   // the levels' rows in it, and the header's sector in a row
    int slots;
};
// Where a level's data file is, from its header, and where the three blobs are among the file's (offset, size) pairs
struct Header {
    std::uint32_t bytes;            // its length, which it holds itself in the word at `length`
    std::uint32_t length;
    std::uint32_t base;             // the word the file's sector counts from (kAbsolute: from the disc's start; kHeader: the header's own)
    std::uint32_t file;             // the file's sector and length in sectors
    std::uint32_t index, gs_ram, data;
};
constexpr std::uint32_t kAbsolute = ~0u, kHeader = ~1u;

constexpr Table kFirstTable{1500, 6 * 2048, 0x28c8, 8, 0, 19};  // (word 0 of the table of contents: 1; word 1: its length)
constexpr Table kThirdTable{1001, 0x8000, 0x7400, 0x18, 8, 128};
constexpr Table kDeadlockedTable{1001, 0x1a * 2048, 0xc430, 0x18, 8, 126};

constexpr Header kHeaders[] = {
    {0x2434, 4, kAbsolute, 8, 2, 3, 10},
    {0x60, 0, kHeader, 0x10, 1, 2, 9},
    {0x60, 0, 4, 0x10, 1, 2, 9},
    {0xc68, 0, 4, 0x18, 2, 3, 10},
};
const Header& header_of(Game g) { return kHeaders[static_cast<std::size_t>(g) - 1]; }

bool part(const Bytes& file, std::uint32_t pair, const char* what, Bytes& out, std::uint32_t& stored, std::string& error) {
    const std::size_t at = word(file, 8 * std::size_t{pair}), size = word(file, 8 * std::size_t{pair} + 4);
    stored = static_cast<std::uint32_t>(size);
    if (size == 0 || at > file.size() || size > file.size() - at) {
        error = std::string("its ") + what + " is not in its file";
        return false;
    }
    if (!formats::is_wad_lz(file.data() + at, size)) {
        out.assign(file.data() + at, file.data() + at + size);
        return true;
    }
    if (formats::wad_lz_decompress(file.data() + at, size, out)) return true;
    error = std::string("its ") + what + " does not decompress";
    return false;
}

}  // namespace

bool LevelDisc::open(Game game, const std::filesystem::path& image, std::string& error) {
    game_ = game;
    if (iso_.open(image)) return load(error);
    error = iso_.error();
    return false;
}
bool LevelDisc::open(Game game, std::span<const std::byte> image, std::string& error) {
    game_ = game;
    if (iso_.open(image)) return load(error);
    error = iso_.error();
    return false;
}

bool LevelDisc::sectors(std::uint64_t first, std::uint64_t bytes, Bytes& out) const {
    return bytes <= kMaxFile && iso_.read_at(first * io::kIsoSector, bytes, out) && out.size() == bytes;
}

bool LevelDisc::load(std::string& error) {
    levels_.clear();
    print_.clear();
    if (!find_levels(error)) return false;
    std::sort(levels_.begin(), levels_.end(), [](const Level& a, const Level& b) { return a.number < b.number; });
    if (levels_.empty()) {
        error = "no level found on the disc";
        return false;
    }
    std::string what = std::to_string(iso_.image_size()) + "\n" + iso_.system_cnf() + "\n";
    for (const Level& l : levels_) what += std::to_string(l.number) + " " + std::to_string(l.sector) + "\n";
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(content::content_id(reinterpret_cast<const std::uint8_t*>(what.data()), what.size()).a));
    print_ = hex;
    return true;
}

bool LevelDisc::find_levels(std::string& error) {
    if (game_ == Game::kRac2) {
        for (const auto& [name, file] : iso_.files()) {
            constexpr std::string_view kStart = "G/LEVEL", kEnd = ".WAD";
            if (!name.starts_with(kStart) || !name.ends_with(kEnd)) continue;
            const std::string n = name.substr(kStart.size(), name.size() - kStart.size() - kEnd.size());
            if (!n.empty() && n.size() <= 3 && n.find_first_not_of("0123456789") == std::string::npos) levels_.push_back({std::stoi(n), file.lba});
        }
        return true;
    }
    const Table& t = game_ == Game::kRac1 ? kFirstTable : game_ == Game::kRac3 ? kThirdTable : kDeadlockedTable;
    Bytes toc;
    if (!sectors(t.sector, t.bytes, toc)) {
        error = "the disc is too short for its table of levels";
        return false;
    }
    if (game_ == Game::kRac1) {
        // a header says which level it is and its own length; when no row of the table is one (another version's table), any row of
        // the table of contents may be, as that game's setup looks for them
        if (word(toc, 0) != 1) {
            error = "no table of levels where the game keeps it";
            return false;
        }
        const std::uint32_t length = kHeaders[0].bytes;
        const auto look = [&](std::size_t from, std::size_t to) {
            for (std::size_t at = from; at + 8 <= to; at += 8) {
                const std::uint32_t sector = word(toc, at);
                Bytes head;
                if (sector == 0 || !sectors(sector, 8, head) || word(head, 4) != length || word(head, 0) > 999) continue;
                const int number = static_cast<int>(word(head, 0));
                if (std::none_of(levels_.begin(), levels_.end(), [&](const Level& l) { return l.number == number; })) levels_.push_back({number, sector});
            }
        };
        look(t.at, t.at + std::size_t{t.row} * static_cast<std::size_t>(t.slots));
        if (levels_.empty()) look(8, std::min<std::size_t>(word(toc, 4), toc.size()));
        return true;
    }
    for (int i = 0; i < t.slots; ++i) {
        const std::uint32_t sector = word(toc, t.at + std::size_t{t.row} * static_cast<std::size_t>(i) + t.field);
        if (sector != 0) levels_.push_back({i, sector});
    }
    return true;
}

std::vector<int> LevelDisc::levels() const {
    std::vector<int> out;
    for (const Level& l : levels_) out.push_back(l.number);
    return out;
}

// The level's header, and the sector its files' count from
bool LevelDisc::read_head(int level, Bytes& head, std::uint64_t& base, std::string& error) const {
    const auto it = std::find_if(levels_.begin(), levels_.end(), [&](const Level& l) { return l.number == level; });
    if (it == levels_.end()) {
        error = "not on this disc";
        return false;
    }
    const Header& h = header_of(game_);
    if (!sectors(it->sector, h.bytes, head) || word(head, h.length) != h.bytes) {
        error = "no header where the disc's table says";
        return false;
    }
    base = h.base == kAbsolute ? 0 : h.base == kHeader ? it->sector : word(head, h.base);
    return true;
}

bool LevelDisc::read_bank(int level, int bank, Bytes& out, std::string& error) const {
    out.clear();
    std::string why;
    const auto fail = [&](const std::string& what) {
        error = "level " + std::to_string(level) + ": " + what;
        return false;
    };
    Bytes head;
    std::uint64_t base = 0;
    if (!read_head(level, head, base, why)) return fail(why);
    if (bank < 0 || bank >= kBanks) return fail("no such sound bank");
    const Header& h = header_of(game_);
    if (game_ == Game::kRac1) {  // (one of the data file's parts; its levels have no chunks)
        if (bank != 0) return true;
        const std::uint64_t first = base + word(head, h.file), length = std::uint64_t{word(head, h.file + 4)} * io::kIsoSector;
        Bytes pairs;
        if (!sectors(first, 0x10, pairs)) return fail("its data file could not be read");
        const std::uint64_t at = word(pairs, 8), size = word(pairs, 12);
        if (size == 0) return true;
        if (at + size > length || size > kMaxFile || !iso_.read_at(first * io::kIsoSector + at, size, out) || out.size() != size) return fail("its sound bank could not be read");
        return true;
    }
    const bool last = game_ == Game::kDeadlocked, mission = bank >= kMissionBanks;
    if (bank != 0 && mission != last) return true;  // (only Deadlocked has missions' banks, and it has no chunks')
    const std::uint32_t at = bank == 0 ? (last ? 0x20 : 0x18) : mission ? 0x860 + 8 * static_cast<std::uint32_t>(bank - kMissionBanks) : 0x48 + 8 * static_cast<std::uint32_t>(bank - kChunkBanks);
    const std::uint64_t count = word(head, at + 4);
    if (count == 0) return true;
    if (!sectors(base + word(head, at), count * io::kIsoSector, out)) return fail("its sound bank could not be read");
    return true;
}

bool LevelDisc::read_core(int level, formats::LevelCore& out, std::string& error) const {
    out = formats::LevelCore{};
    out.level = level;
    std::string why;
    const auto fail = [&](const std::string& what) {
        error = "level " + std::to_string(level) + ": " + what;
        return false;
    };
    Bytes head, file;
    std::uint64_t base = 0;
    if (!read_head(level, head, base, why)) return fail(why);
    const Header& h = header_of(game_);
    const std::uint64_t count = word(head, h.file + 4);
    if (count == 0 || !sectors(base + word(head, h.file), count * io::kIsoSector, file)) return fail("its data file could not be read");
    std::uint32_t stored = 0;
    if (!part(file, h.index, "index", out.index, stored, why) || !part(file, h.gs_ram, "gs_ram", out.gs_ram, stored, why) ||
        !part(file, h.data, "core_data", out.data, stored, why))
        return fail(why);
    if (game_ == Game::kDeadlocked) out.texels = formats::TexelOrder::Blocks;
    out.mips_by_page = game_ == Game::kRac1;
    return formats::parse_level_core(out, stored, error);
}

}  // namespace rac::borrow
