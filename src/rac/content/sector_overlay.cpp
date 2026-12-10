// A disc read through the mods (see sector_overlay.h).
#include <rac/content/sector_overlay.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

namespace rac::content {

namespace fs = std::filesystem;

std::uint64_t SectorOverlay::stamp(const void* bytes, std::size_t n) {
    std::uint64_t h = 14695981039346656037ull;  // (FNV-1a, 64 bits: its offset basis; cook.cpp keeps rac1's own, a digit short)
    for (std::size_t i = 0; i < n; ++i) h = (h ^ static_cast<const std::uint8_t*>(bytes)[i]) * 1099511628211ull;
    return h;
}

std::size_t SectorOverlay::add_build(const fs::path& build_dir, const std::string& mod) {
    std::error_code ec;
    const fs::path dir = build_dir / "sectors";
    if (!fs::is_directory(dir, ec)) return 0;
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(dir, ec))
        if (e.is_regular_file() && e.path().extension() == ".bin") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    std::size_t n = 0;
    for (const fs::path& f : files) {
        const std::string stem = f.stem().string();
        char* end = nullptr;
        const unsigned long long lba = std::strtoull(stem.c_str(), &end, 16);
        if (stem.size() != 8 || end != stem.c_str() + stem.size()) {
            say("sectors/" + f.filename().string() + " of " + mod + ": not a sector's name (8 hexadecimal digits): not used");
            continue;
        }
        std::ifstream in(f, std::ios::binary);
        std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const std::string name = "sectors/" + f.filename().string() + " of " + mod;
        std::ifstream o(fs::path(f).replace_extension(".orig"));
        std::string word, hex;
        if (!(o >> word >> hex) || word != "fnv1a64" || hex.size() != 16) {
            say(name + ": no stamp of the disc's sectors it replaces (its .orig): not used");
            continue;
        }
        if (!read_) {
            say(name + ": the disc cannot be read to check it: not used");
            continue;
        }
        if (!bytes.empty() && bytes.size() % sector_ == 0) {  // (else add() says why it is refused)
            std::vector<std::uint8_t> disc(bytes.size());
            const bool got = read_(lba, bytes.size() / sector_, disc.data());
            char want[17];
            std::snprintf(want, sizeof want, "%016llx", static_cast<unsigned long long>(stamp(disc.data(), disc.size())));
            if (!got || hex != want) {
                say(name + ": made from another disc (the sectors it replaces differ on this one): not used");
                continue;
            }
        }
        if (add(lba, std::move(bytes), mod)) ++n;
    }
    return n;
}

bool SectorOverlay::add(std::uint64_t lba, std::vector<std::uint8_t> bytes, const std::string& mod) {
    char at[32];
    std::snprintf(at, sizeof at, "%08llx", static_cast<unsigned long long>(lba));
    const std::string name = "sectors " + std::string(at) + " of " + mod;
    if (bytes.empty() || bytes.size() % sector_ != 0) {
        say(name + ": " + std::to_string(bytes.size()) + " bytes, not whole sectors: not used");
        return false;
    }
    const std::uint64_t count = bytes.size() / sector_;
    if (disc_sectors_ != 0 && (lba >= disc_sectors_ || count > disc_sectors_ - lba)) {
        say(name + ": past the disc's end: not used");
        return false;
    }
    auto it = std::lower_bound(patches_.begin(), patches_.end(), lba, [](const Patch& p, std::uint64_t v) { return p.first < v; });
    const Patch* clash = nullptr;
    if (it != patches_.end() && it->first < lba + count) clash = &*it;
    if (it != patches_.begin() && std::prev(it)->first + std::prev(it)->count > lba) clash = &*std::prev(it);
    if (clash != nullptr) {
        say(name + ": overlaps " + clash->mod + "'s (earlier in the load order): not used");
        return false;
    }
    patches_.insert(it, Patch{lba, count, std::move(bytes), mod});
    say(name + ": " + std::to_string(count) + " sectors");
    return true;
}

bool SectorOverlay::apply(std::uint64_t lba, std::uint64_t sectors, void* dst) const {
    if (patches_.empty() || sectors == 0) return false;
    const std::uint64_t end = lba + sectors;
    auto it = std::upper_bound(patches_.begin(), patches_.end(), lba, [](std::uint64_t v, const Patch& p) { return v < p.first; });
    if (it != patches_.begin()) --it;
    bool any = false;
    for (; it != patches_.end() && it->first < end; ++it) {
        const std::uint64_t a = std::max(lba, it->first), b = std::min(end, it->first + it->count);
        if (a >= b) continue;
        std::memcpy(static_cast<std::uint8_t*>(dst) + (a - lba) * sector_, it->bytes.data() + (a - it->first) * sector_,
                    static_cast<std::size_t>((b - a) * sector_));
        any = true;
    }
    return any;
}

}  // namespace rac::content
