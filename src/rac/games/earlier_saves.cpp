// The other games' save folders (earlier_saves.h).
#include <rac/games/earlier_saves.h>

#include <rac/platform/platform.h>

#include <algorithm>
#include <array>
#include <system_error>

namespace rac::games {

namespace fs = std::filesystem;

namespace {

struct Named {
    const char* name;
    const char* region;
};
// A game's save folders by its discs: the console's letter ("BA", "BE", "BI"), the disc's serial, the game's own word
constexpr std::array<std::array<Named, 4>, 4> kNames = {{
    {{{"BASCUS-97199RATCHET", "NTSC-U"}, {"BESCES-50916RATCHET", "PAL"}, {"BISCPS-15037RATCHET", "NTSC-J"}}},
    {{{"BASCUS-97268RATCHET", "NTSC-U"}, {"BESCES-51607RATCHET", "PAL"}, {"BISCPS-15056RATCHET", "NTSC-J"}, {"BASCKA-20011RATCHET", "NTSC-K"}}},
    {{{"BASCUS-97353RATCHET", "NTSC-U"}, {"BESCES-52456RATCHET", "PAL"}}},
    {{{"BASCUS-97465RATCHET", "NTSC-U"}, {"BESCES-53285RATCHET", "PAL"}}},
}};

constexpr std::size_t kMaxFile = 1u << 20;  // (the largest save of the four games is 135 KB)

std::uint32_t word(const std::vector<std::uint8_t>& f, std::size_t at) {
    return f[at] | static_cast<std::uint32_t>(f[at + 1]) << 8 | static_cast<std::uint32_t>(f[at + 2]) << 16 | static_cast<std::uint32_t>(f[at + 3]) << 24;
}

std::vector<std::uint8_t> read_save(const fs::path& path) {
    std::vector<std::uint8_t> out;
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return out;
    const std::uintmax_t size = fs::file_size(path, ec);
    if (ec || size > kMaxFile) return out;
    std::FILE* f = platform::open_file(path, "rb");
    if (f == nullptr) return out;
    out.resize(static_cast<std::size_t>(size));
    out.resize(std::fread(out.data(), 1, out.size(), f));
    std::fclose(f);
    return out;
}

void add(Game g, const fs::path& card, std::vector<SaveFolder>& out) {
    for (const Named& n : kNames[static_cast<std::size_t>(g) - 1]) {
        if (n.name == nullptr || std::any_of(out.begin(), out.end(), [&](const SaveFolder& s) { return s.name == n.name; })) continue;
        std::error_code ec;
        SaveFolder s{card / n.name, n.name, n.region};
        if (fs::is_directory(s.path, ec) && !card_files(s).empty()) out.push_back(std::move(s));
    }
}

}  // namespace

// The file: u32 the game block's size, u32 a level block's, the game block, the levels'. A block: u32 its length from +8, u32 its
// checksum, records (u32 id, u32 size, the bytes up to a multiple of 4), the record (-1, 0)
bool sound_save(const std::vector<std::uint8_t>& f) {
    constexpr std::size_t kBlock = 8, kRecords = kBlock + 8;
    if (f.size() < kBlank) return false;
    const std::size_t length = word(f, kBlock), sum = word(f, kBlock + 4), end = kRecords + length;
    if (length < 8 || length > kBlank - kRecords) return false;
    std::uint32_t c = 0xedb88320u;
    for (std::size_t i = kRecords; i < end; ++i) {
        c ^= static_cast<std::uint32_t>(f[i]) << 8;
        for (int k = 0; k < 8; ++k) c = (c & 0x8000u) != 0 ? (c << 1) ^ 0x1f45u : c << 1;
    }
    if (sum == 0 || sum != (c & 0xffffu)) return false;
    for (std::size_t at = kRecords; at + 8 <= end;) {
        const std::uint32_t id = word(f, at), size = word(f, at + 4);
        if (id == 0xffffffffu) return true;
        if (size > end - at - 8) return false;
        at += 8 + ((static_cast<std::size_t>(size) + 3) & ~std::size_t{3});
    }
    return false;
}

std::vector<std::pair<std::string, std::vector<std::uint8_t>>> card_files(const SaveFolder& folder) {
    std::vector<std::pair<std::string, std::vector<std::uint8_t>>> out;
    bool any = false;
    for (int n = 0; n < 5; ++n) {
        std::string name = "save" + std::to_string(n) + ".bin";
        std::vector<std::uint8_t> f = read_save(folder.path / name);
        if (sound_save(f)) any = true;
        else f.assign(kBlank, 0);
        out.emplace_back(std::move(name), std::move(f));
    }
    if (!any) out.clear();
    return out;
}

std::vector<SaveFolder> save_folders(Game g, const Places& p) {
    std::vector<SaveFolder> out;
    for (const fs::path& card : card_places(g, p)) add(g, card, out);
    return out;
}

std::vector<SaveFolder> save_folders_in(Game g, const fs::path& given) {
    std::vector<SaveFolder> out;
    if (given.empty()) return out;
    for (const fs::path& card : {given, given / "memcard", given / "mc0", given / "saves" / "mc0", given / "saves"}) add(g, card, out);
    if (out.empty())  // (the save folder itself)
        for (const Named& n : kNames[static_cast<std::size_t>(g) - 1])
            if (n.name != nullptr && given.filename() == n.name) add(g, given.parent_path(), out);
    return out;
}

}  // namespace rac::games
