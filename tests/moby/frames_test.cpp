#include "cases.h"
#include <rac/moby/animation.h>
#include <rac/moby/layout.h>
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
}  // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;

constexpr uint32_t object = 0x1800000;
using Record = std::array<uint8_t, 0x100>;

template <class G> int compare(EeInterpreter& ee, Fingerprint* hash, uint32_t entry, uint32_t captures) {
    const moby::Moby<G> m(object);
    constexpr uint32_t cls = object + 0x1000, set = object + 0x2000;
    constexpr uint32_t anim = G::kAnim;
    uint64_t seed = 913;
    auto word = [&]() -> uint32_t { return (seed = seed * 6364136223846793005ull + 1) >> 32; };
    int failures = 0, saved = 0;
    for (int i = 0; i < 8192; ++i) {
        Record initial;
        for (auto& b : initial) b = word();
        if (i & 1) initial[anim + 2] = 0xff;
        if (i % 3 == 0) initial[anim + 3] = initial[anim + 2];
        const bool captured = initial[anim + 2] == 0xff;
        saved += captured;
        std::memcpy(&initial[0x24], &cls, sizeof(cls));
        for (unsigned j = 0; j < 2; ++j) {
            const uint32_t index = initial[anim + 2 + j];
            const uint32_t seq = set + 0x800 * index;
            ee_write(cls + 0x48 + index * 4, seq);
            ee_write<uint32_t>(seq + 0x10, word());
            ee_write<uint32_t>(seq + 0x1c + initial[anim + j] * 4, word());
        }
        auto* const ram = ee_ram_ptr(object);
        std::memcpy(ram, initial.data(), initial.size());
        const auto pair = moby::moby_anim_frames(m, captures);
        Record actual;
        std::memcpy(actual.data(), ram, actual.size());
        if (hash) {
            if (pair.captured != captured) return 1;
            hash->add(actual, pair.first_offset, pair.first, pair.second_slot, pair.second_offset,
                      pair.second_entry, pair.second, pair.captured);
            continue;
        }
        std::memcpy(ram, initial.data(), initial.size());
        if (!ee.call(entry, {object})) return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
        const auto& r = ee.cpu().gpr;
        if (std::memcmp(ram, actual.data(), actual.size()) || pair.captured != captured ||
            pair.second_slot != r[4].lo || pair.second_offset != r[5].lo || pair.second_entry != r[2].lo ||
            pair.second != uint32_t(r[3].lo) || (!captured && (pair.first_offset != r[6].lo || pair.first != uint32_t(r[7].lo)))) {
            if (++failures <= 2) std::fprintf(stderr, "%06x case %d captured %d\n", entry, i, captured);
        }
    }
    if (!hash) std::printf("%06x: %d of 8192 differ (%d captured)\n", entry, failures, saved);
    return failures || !saved || saved == 8192;
}

static int exercise(EeInterpreter& ee, int g, Fingerprint* hash) {
    switch (g) {
        case 1: return compare<moby::Rac1>(ee, hash, 0x24ebc0, 0x18ecc0);
        case 2: return compare<moby::Rac2>(ee, hash, 0x3062a8, 0x1d1fc0);
        case 3: return compare<moby::Rac3>(ee, hash, 0x436350, 0x1f4bc0);
        default: return 2;
    }
}

int main(int argc, char** argv) {
    init_memory();
    if (argc == 1) {
        using G = moby::Rac1;
        const moby::Moby<G> m(object);
        const moby::Animation<G> a(m);
        a.sequence(0) = 0xff;
        a.key(0) = 3;
        ee_write<uint32_t>(object + 0x24, object + 0x1000);
        ee_write<uint32_t>(object + 0x1048, object + 0x2000);
        ee_write<uint32_t>(object + 0x201c, 123);
        moby::moby_anim_frames(m, 0x600000);
        if (a.root() != 255 || a.flags() != 0 || a.frame(0) != 0x601800 || a.frame(1) != 123) return 1;
    }
    constexpr uint64_t expected[] = {0x6bbebce6a5319831, 0x3c04df9fee5b8fea, 0x9ace4c66806245f0};
    return run_cases(argc, argv, expected, exercise);
}
