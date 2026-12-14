// tests/content: rac::content's SectorOverlay (sector_overlay.h; docs/modding.md, step M8): patches over a made-up disc,
// their order, refusals and reads across their edges.
#include <rac/content/sector_overlay.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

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

static std::vector<std::uint8_t> fill(std::size_t sectors, std::uint8_t v) { return std::vector<std::uint8_t>(sectors * 16, v); }

int main(int argc, char** argv) {
    const fs::path root = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "rac_sector_overlay_test";
    fs::remove_all(root);
    std::vector<std::string> log;
    SectorOverlay o(16);  // (16-byte sectors: small reads to check by hand)
    o.set_log([&](const std::string& s) { log.push_back(s); });
    o.set_disc_sectors(100);
    CHECK(o.empty());
    std::vector<std::uint8_t> disc(100 * 16, 0xee), dst;
    dst = disc;
    CHECK(!o.apply(0, 100, dst.data()) && dst == disc);  // (no patches: the image's bytes)

    CHECK(o.add(10, fill(3, 1), "a"));                  // 10..12
    CHECK(o.add(20, fill(2, 2), "a"));                  // 20..21
    CHECK(!o.add(12, fill(2, 3), "b"));                 // overlaps a's 10..12 (its end)
    CHECK(!o.add(8, fill(3, 3), "b"));                  // overlaps a's start
    CHECK(!o.add(19, fill(5, 3), "b"));                 // covers a's 20..21
    CHECK(o.add(13, fill(1, 4), "b"));                  // just after: taken
    CHECK(!o.add(99, fill(2, 5), "b"));                 // past the end
    CHECK(!o.add(30, std::vector<std::uint8_t>(20), "b"));  // not whole sectors
    CHECK(o.size() == 3);
    CHECK(log.size() == 8 && log[2] == "sectors 0000000c of b: overlaps a's (earlier in the load order): not used");
    CHECK(log[6] == "sectors 00000063 of b: past the disc's end: not used");

    // a read across the patches' edges: each sector its patch's or the image's
    dst.assign(disc.begin() + 9 * 16, disc.begin() + 23 * 16);
    CHECK(o.apply(9, 14, dst.data()));
    const std::uint8_t want[14] = {0xee, 1, 1, 1, 4, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 2, 2, 0xee};
    bool same = true;
    for (int s = 0; s < 14; ++s)
        for (int b = 0; b < 16; ++b) same = same && dst[static_cast<std::size_t>(s * 16 + b)] == want[s];
    CHECK(same);
    dst.assign(16, 0xee);
    CHECK(o.apply(11, 1, dst.data()) && dst == std::vector<std::uint8_t>(16, 1));  // (inside a patch)
    CHECK(!o.apply(14, 6, dst.data()));                                            // (between two)

    // a build's folder: files by their first sector, a name that is not one refused, the next mod's overlap refused
    auto put = [](const fs::path& p, std::size_t n, std::uint8_t v) {
        fs::create_directories(p.parent_path());
        std::ofstream(p, std::ios::binary).write(std::string(n, static_cast<char>(v)).data(), static_cast<std::streamsize>(n));
    };
    // (the disc: sector s holds bytes s; a patch's .orig the stamp of the sectors it replaces there)
    auto disc_of = [](std::uint64_t lba, std::uint64_t n) {
        std::vector<std::uint8_t> v;
        for (std::uint64_t s = lba; s < lba + n; ++s) v.insert(v.end(), 16, static_cast<std::uint8_t>(s));
        return v;
    };
    auto orig = [&](const fs::path& p, std::uint64_t lba, std::uint64_t n) {
        const auto v = disc_of(lba, n);
        char hex[40];
        std::snprintf(hex, sizeof hex, "fnv1a64 %016llx\n", static_cast<unsigned long long>(SectorOverlay::stamp(v.data(), v.size())));
        std::ofstream(p) << hex;
    };
    put(root / "m1" / "sectors" / "00000040.bin", 32, 7);
    orig(root / "m1" / "sectors" / "00000040.orig", 0x40, 2);
    put(root / "m1" / "sectors" / "notasector.bin", 16, 7);
    put(root / "m1" / "sectors" / "00000050.txt", 16, 7);
    put(root / "m1" / "sectors" / "00000060.bin", 16, 7);  // (no .orig: refused)
    put(root / "m2" / "sectors" / "00000041.bin", 16, 8);
    orig(root / "m2" / "sectors" / "00000041.orig", 0x41, 1);
    put(root / "m2" / "sectors" / "00000042.bin", 16, 8);
    orig(root / "m2" / "sectors" / "00000042.orig", 0x42, 1);
    put(root / "m2" / "sectors" / "00000044.bin", 16, 8);
    orig(root / "m2" / "sectors" / "00000044.orig", 0x45, 1);  // (made from another disc: its sectors differ here)
    SectorOverlay none(16);
    none.set_log([&](const std::string& s) { log.push_back(s); });
    CHECK(none.add_build(root / "m1", "m1") == 0);  // (no reader: nothing can be checked, nothing taken)
    SectorOverlay b(16);
    b.set_disc_sectors(100);
    b.set_disc_reader([&](std::uint64_t lba, std::uint64_t n, void* dst) {
        const auto v = disc_of(lba, n);
        std::memcpy(dst, v.data(), v.size());
        return lba + n <= 100;
    });
    log.clear();
    b.set_log([&](const std::string& s) { log.push_back(s); });
    CHECK(b.add_build(root / "m1", "m1") == 1 && b.add_build(root / "m2", "m2") == 1 && b.add_build(root / "none", "x") == 0);
    dst.assign(48, 0);
    CHECK(b.apply(0x40, 3, dst.data()) && dst[0] == 7 && dst[16] == 7 && dst[32] == 8);
    dst.assign(16, 0);
    CHECK(!b.apply(0x44, 1, dst.data()) && !b.apply(0x60, 1, dst.data()));
    bool other = false, unstamped = false;
    for (const auto& l : log) {
        other = other || l == "sectors/00000044.bin of m2: made from another disc (the sectors it replaces differ on this one): not used";
        unstamped = unstamped || l == "sectors/00000060.bin of m1: no stamp of the disc's sectors it replaces (its .orig): not used";
    }
    CHECK(other && unstamped);
    for (const auto& l : log) std::printf("  %s\n", l.c_str());

    std::printf("%s\n", g_fail == 0 ? "sector_overlay: all checks passed" : "sector_overlay: checks failed");
    return g_fail == 0 ? 0 : 1;
}
