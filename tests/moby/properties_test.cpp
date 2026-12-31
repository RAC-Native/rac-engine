#include "cases.h"
#include <rac/moby/properties.h>
#include <rac/moby/layout.h>

#include <array>
#include <string>

namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return {}; }
uint32_t hw_read32(uint32_t) { return 0; }
void hw_write32(uint32_t, uint32_t) {}
}  // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;
namespace {
constexpr uint32_t base = 0x1800000;
using Bytes = std::array<unsigned char, 0x300>;

template <class G>
int compare(EeInterpreter& ee, Fingerprint* hash, uint32_t test, uint32_t copy, uint32_t hero_slot, uint32_t kind) {
    using Object = moby::Moby<G>;
    uint64_t seed = 9077;
    int bad_test = 0, bad_copy = 0;
    for (unsigned i = 0; i < 4096; ++i) {
        const uint32_t m = base + 0x40, hero = i % 3 ? m + 0x100 : m;
        const uint32_t input = i % 4 ? m : 0;
        for (unsigned j = 0; j < sizeof(Bytes); j += 8)
            ee_write(base + j, seed = seed * 6364136223846793005ull + 1);
        ee_write<uint16_t>(m + kind, i % 4 == 2 ? 0x47 : i % 4 == 1 ? 0xff47 : seed);
        ee_write(hero_slot, hero);
        Bytes before, after;
        std::memcpy(before.data(), ee_ram_ptr(base), before.size());
        const auto match = moby::moby_is_class_0x47(Object(input));
        if (std::memcmp(before.data(), ee_ram_ptr(base), before.size())) return 1;
        const uint64_t word = moby::moby_copy_hero_color(Object(m), Object(hero));
        std::memcpy(after.data(), ee_ram_ptr(base), after.size());
        if (hash) {
            hash->add(match, word, after);
            continue;
        }
        std::memcpy(ee_ram_ptr(base), before.data(), before.size());
        if (!ee.call(test, {input})) return 2;
        if (ee.cpu().r32(2) != uint32_t(match) || std::memcmp(before.data(), ee_ram_ptr(base), before.size())) ++bad_test;
        if (!ee.call(copy, {m})) return 2;
        if (std::memcmp(after.data(), ee_ram_ptr(base), after.size()) || ee_read<uint32_t>(hero_slot) != hero ||
            ee.cpu().gpr[5].lo != word || ee.cpu().r32(3) != hero || ee.cpu().r32(2) != ((hero_slot + 0x8000) & 0xffff0000))
            ++bad_copy;
    }
    if (!hash) std::printf("%06x / %06x: %d / %d of 4096 differ\n", test, copy, bad_test, bad_copy);
    return bad_test || bad_copy;
}
}  // namespace

int main(int argc, char** argv) {
    init_memory();
    constexpr uint64_t expected[] = {0x42080139b1196d39, 0x4bc53f982f0a47db, 0x4bc53f982f0a47db};
    return run_cases(argc, argv, expected, [](EeInterpreter& ee, int game, Fingerprint* hash) {
        switch (game) {
        case 1: return compare<moby::Rac1>(ee, hash, 0x211360, 0x25d1b8, 0x1413d0, 0xa6);
        case 2: return compare<moby::Rac2>(ee, hash, 0x2b3c78, 0x314d00, 0x18c0b0, 0xaa);
        default: return compare<moby::Rac3>(ee, hash, 0x4ea1d8, 0x4475d0, 0x1a71a0, 0xaa);
        }
    });
}
