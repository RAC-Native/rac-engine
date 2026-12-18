// tests/io/compare.cpp: rac::io::IsoImage against the games' own readers on the player's discs (tests/io/compare.sh builds it).
// compare <image>...: every file of rac2's tree, rac1's root names, finds and version, Deadlocked's boot file; in a file and mapped.
#include <rac/io/iso9660.h>
#include <rac/io/mapped_file.h>

#include "formats/iso9660.h"  // rac2's

#include <cstdio>
#include <cstring>
#include <span>

namespace rac1_setup {
constexpr std::size_t SECTOR = 2048;
#include "rac1_iso.inc"  // rac1's iso9660_find_file, iso9660_list_root, iso9660_version (compare.sh cuts them from its setup)
}  // namespace rac1_setup

namespace dl_disc {
// Deadlocked's boot file (runtime/kernel/disc.cpp, disc_boot_file), on the bytes in memory
std::string boot_file(std::span<const std::byte> iso) {
    auto rd = [&](std::uint64_t off, std::size_t n) {
        std::vector<std::uint8_t> b;
        if (off + n <= iso.size()) b.assign(reinterpret_cast<const std::uint8_t*>(iso.data()) + off, reinterpret_cast<const std::uint8_t*>(iso.data()) + off + n);
        return b;
    };
    std::string out;
    const std::vector<std::uint8_t> pvd = rd(16 * 2048, 2048);
    if (pvd.size() == 2048 && std::memcmp(&pvd[1], "CD001", 5) == 0) {
        std::uint32_t lba = 0, size = 0;
        std::memcpy(&lba, &pvd[156 + 2], 4);
        std::memcpy(&size, &pvd[156 + 10], 4);
        const std::vector<std::uint8_t> dir = size < 0x10000 ? rd(static_cast<std::uint64_t>(lba) * 2048, size) : std::vector<std::uint8_t>{};
        for (std::size_t o = 0; o < dir.size();) {
            const std::uint8_t len = dir[o];
            if (len == 0) {
                o = (o / 2048 + 1) * 2048;
                continue;
            }
            if (o + len > dir.size() || len < 34) break;
            const std::string name(reinterpret_cast<const char*>(&dir[o + 33]), dir[o + 32]);
            if (name.rfind("SYSTEM.CNF", 0) == 0) {
                std::uint32_t flba = 0, fsize = 0;
                std::memcpy(&flba, &dir[o + 2], 4);
                std::memcpy(&fsize, &dir[o + 10], 4);
                const std::vector<std::uint8_t> cnf = fsize < 2048 ? rd(static_cast<std::uint64_t>(flba) * 2048, fsize) : std::vector<std::uint8_t>{};
                const std::string txt(cnf.begin(), cnf.end());
                const std::size_t b = txt.find("cdrom0:\\");
                if (b != std::string::npos) {
                    const std::size_t e = txt.find_first_of(";\r\n", b + 8);
                    out = txt.substr(b + 8, e == std::string::npos ? std::string::npos : e - (b + 8));
                }
                break;
            }
            o += len;
        }
    }
    return out;
}
}  // namespace dl_disc

int main(int argc, char** argv) {
    int bad = 0;
    for (int a = 1; a < argc; ++a) {
        const char* path = argv[a];
        int diffs = 0;
        auto diff = [&](const std::string& what) {
            if (diffs++ < 5) std::printf("  DIFFERENT: %s\n", what.c_str());
        };
        rac::io::MappedFile mapped(path);
        const std::span<const std::byte> bytes(mapped.data(), mapped.size());
        rac::io::IsoImage file, mem;
        rac2::formats::Iso own;
        if (!file.open(path) || !mem.open(bytes) || !own.open(path)) {
            std::printf("%s: not opened (%s / %s / %s)\n", path, file.error().c_str(), mem.error().c_str(), own.error().c_str());
            ++bad;
            continue;
        }
        // rac2's whole tree
        if (own.files().size() != file.files().size()) diff("count " + std::to_string(own.files().size()) + " / " + std::to_string(file.files().size()));
        std::size_t checked = 0;
        for (const auto& [name, f] : own.files()) {
            const rac::io::IsoFile* e = file.find(name);
            const rac::io::IsoFile* m = mem.find(name);
            if (e == nullptr || m == nullptr || e->lba != f.lba || e->size != f.size || m->lba != f.lba || m->size != f.size) diff(name);
            ++checked;
        }
        if (file.files() .size() != mem.files().size()) diff("file / memory counts");
        // rac1's root, finds and version
        // (by design: rac1's list has the root's "." and ".." records, which no caller looks at, and its find answers for a directory
        // too; IsoImage's has neither: the root's other names in the same order, and find for files alone)
        std::vector<std::string> root = rac1_setup::iso9660_list_root(bytes);
        std::erase_if(root, [](const std::string& n) { return n.size() == 1 && (n[0] == 0 || n[0] == 1); });
        if (root != file.root_names()) diff("root names");
        for (const std::string& n : root) {
            std::uint32_t lba = 0, size = 0;
            const bool got = rac1_setup::iso9660_find_file(bytes, n, lba, size);
            const rac::io::IsoFile* e = file.find(n);
            if (file.directories().count(n) != 0) {
                if (e != nullptr || !got) diff("rac1 directory " + n);
                continue;
            }
            if (got != (e != nullptr) || (got && (e->lba != lba || e->size != size))) diff("rac1 find " + n);
        }
        if (rac1_setup::iso9660_version(bytes) != file.version()) diff("version " + rac1_setup::iso9660_version(bytes) + " / " + file.version());
        // Deadlocked's boot file
        if (dl_disc::boot_file(bytes) != file.boot_file()) diff("boot file " + dl_disc::boot_file(bytes) + " / " + file.boot_file());
        // a file's bytes, read both ways
        std::vector<std::uint8_t> x, y, z;
        const auto biggest = std::max_element(own.files().begin(), own.files().end(), [](auto& p, auto& q) { return p.second.size < q.second.size; });
        if (!file.read(biggest->second.lba, 1 << 20, x) || !mem.read(biggest->second.lba, 1 << 20, y) || !own.read(biggest->second.lba, 1 << 20, z) ||
            x != y || x != z)
            diff("bytes of " + biggest->first);
        std::printf("%s: %zu files, root %zu, boot %s, version %s: %s\n", path, checked, root.size(), file.boot_file().c_str(), file.version().c_str(),
                    diffs == 0 ? "the same" : "DIFFERENT");
        if (diffs != 0) ++bad;
    }
    return bad == 0 ? 0 : 1;
}
