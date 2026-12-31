#include "cases.h"
#include <rac/moby/relocate.h>

#include <array>
#include <string>

namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return {}; }
uint32_t hw_read32(uint32_t) { return 0; }
void hw_write32(uint32_t, uint32_t) {}
}  // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;
namespace {
int compare(EeInterpreter& ee, int game, Fingerprint* hash) {
    constexpr uint32_t entries[] = {0x240658, 0x2f4980, 0x423db8};
    constexpr uint32_t base = 0x1800000, cls = base + 0x10, seq = base + 0x500;
    constexpr uint32_t sentinel = 0xbadc0de;
    std::array<unsigned char, 0xa00> before, after;
    uint64_t seed = 9077;
    int bad = 0;
    for (unsigned i = 0; i < 4096; ++i) {
        for (unsigned j = 0; j < before.size(); j += 8)
            ee_write(base + j, seed = seed * 6364136223846793005ull + 1);
        const uint32_t index = (seed >> 32) & 255;
        const uint8_t count = (i >> 1) & 255;
        ee_write(cls + 0x48 + index * 4, seq);
        ee_write(seq + 0x10, count);
        if (i & 1) ee_write<uint32_t>(seq + 0x14, 0);
        if (i & 512) ee_write<uint32_t>(seq + 0x1c, 0);
        std::memcpy(before.data(), ee_ram_ptr(base), before.size());
        const auto result = moby::moby_seq_relocate(cls, index);
        const uint32_t v1 = result.count ? result.end : sentinel;
        std::memcpy(after.data(), ee_ram_ptr(base), after.size());
        if (hash) {
            hash->add(after, result.address, result.count, v1);
            continue;
        }
        std::memcpy(ee_ram_ptr(base), before.data(), before.size());
        ee.cpu().set32(3, sentinel);
        if (!ee.call(entries[game - 1], {cls, index})) return 2;
        if (std::memcmp(after.data(), ee_ram_ptr(base), after.size()) || ee.cpu().r32(2) ||
            ee.cpu().r32(3) != v1 || ee.cpu().r32(4) != result.address || ee.cpu().r32(5) != result.count)
            ++bad;
    }
    if (!hash) std::printf("%06x: %d of 4096 differ\n", entries[game - 1], bad);
    return bad != 0;
}
}  // namespace

int main(int argc, char** argv) {
    init_memory();
    constexpr uint64_t expected[] = {0x46b1ebd48787bfdd};
    return run_cases(argc, argv, expected, compare);
}
