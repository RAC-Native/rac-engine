#include "cases.h"
#include <rac/moby/layout.h>
#include <rac/moby/lookup.h>
#include <rac/ps2/ps2_fpu.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return {}; }
uint32_t hw_read32(uint32_t) { return 0; }
void hw_write32(uint32_t, uint32_t) {}
} // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;
namespace {
constexpr uint32_t object = 0x1800000;
template <class G> int compare(EeInterpreter& ee, Fingerprint* hash, uint32_t entry, moby::HitRing ring) {
    const moby::Moby<G> m(object);
    uint64_t seed = 9077;
    auto word = [&]() -> uint32_t { return (seed = seed * 6364136223846793005ull + 1) >> 32; };
    int bad = 0;
    unsigned branches = 0;
    if (hash) std::memset(ee_ram_ptr(ring.entries), 0, 4096);
    for (unsigned i = 0; i < 4096; ++i) {
        for (unsigned j = 0; j < 256; j += 4) ee_write(object + j, word());
        const uint32_t slot = word() & 63;
        const auto addr = ring.entry(slot);
        const uint32_t mask = 1u << (word() % 32);
        const uint32_t keep = i % 5 == 4 ? word() | 1 : 0;
        ring.index(m) = i % 5 == 0 ? 255 : slot;
        ee_write(addr + moby::HitRing::target<G>, i % 5 == 1 ? 0 : object);
        ee_write(addr + 0x24, i % 5 == 2 ? word() | mask : word() & ~mask);
        std::array<unsigned char, 256> before, expected;
        std::array<unsigned char, 4096> hits;
        std::memcpy(before.data(), ee_ram_ptr(object), before.size());
        std::memcpy(hits.data(), ee_ram_ptr(ring.entries), hits.size());
        const auto result = moby::moby_take_hit(m, ring, mask, keep);
        std::memcpy(expected.data(), ee_ram_ptr(object), expected.size());
        if (hash) {
            if (std::memcmp(hits.data(), ee_ram_ptr(ring.entries), hits.size())) return 1;
            hash->add(expected, result.match, result.candidate, result.owner);
            hash->bytes(ee_ram_ptr(addr), 64);
            branches |= 1u << (i % 5);
            continue;
        }
        std::memcpy(ee_ram_ptr(object), before.data(), before.size());
        if (!ee.call(entry, {object, mask, keep, 0})) return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
        if (result.match != ee.cpu().r32(2) || result.candidate != ee.cpu().r32(3) ||
            result.owner != ee.cpu().r32(7) || ee.cpu().r32(8) != 255 ||
            std::memcmp(expected.data(), ee_ram_ptr(object), expected.size()) ||
            std::memcmp(hits.data(), ee_ram_ptr(ring.entries), hits.size()))
            ++bad;
        else
            branches |= 1u << (i % 5);
    }
    if (!hash) std::printf("%06x: %d of 4096 differ\n", entry, bad);
    return bad || branches != 31;
}
} // namespace
static int exercise(EeInterpreter& ee, int g, Fingerprint* hash) {
    switch (g) {
    case 1: return compare<moby::Rac1>(ee, hash, 0x25a420, {0x178100, 0x173e54});
    case 2: return compare<moby::Rac2>(ee, hash, 0x312b68, {0x1c3b80, 0x1bf914});
    case 3: return compare<moby::Rac3>(ee, hash, 0x444358, {0x1eed00, 0x1eaa94});
    default: return 2;
    }
}

int main(int argc, char** argv) {
    init_memory();
    if (argc == 1) {
        const moby::HitRing ring{object + 512, object + 128};
        const moby::Moby<moby::Rac2> m(object);
        ring.index(m) = 0;
        ee_write(ring.entries + 0x38, object);
        ee_write(ring.entries + 0x24, 4u);
        if (moby::moby_take_hit(m, ring, 4, false).match != ring.entries) return 1;
        if (moby::moby_take_hit(m, ring, 2, false).match || ring.index(m) != 255) return 1;
    }
    constexpr uint64_t expected[] = {0x7e241620c3ba9ca5, 0xd3abaefb14ec85ef, 0x3bf952a9b7672d8f};
    return run_cases(argc, argv, expected, exercise);
}
