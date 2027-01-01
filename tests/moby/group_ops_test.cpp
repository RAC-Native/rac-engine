#include "cases.h"
#include <rac/moby/group_ops.h>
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
template <class G>
int compare(EeInterpreter& ee, Fingerprint* hash, uint32_t groups, uint32_t timer, uint32_t state, uint32_t count) {
    constexpr uint32_t base = 0x1800000, list = base + 0x840;
    constexpr uint32_t group = 5;
    const moby::GroupTable table{groups, G::kMobysPtr};
    ee_write(table.pool, base);
    int bad = 0;
    for (unsigned i = 0; i < 4096; ++i) {
        const unsigned n = i % 13;
        const uint32_t value = i % 4 == 0 ? ~0u : (i % 4 == 1 ? i & 127 : i * 0x184f9u);
        ee_write(groups + 4 * group, n ? list : 0u);
        for (unsigned j = 0; j < n; ++j)
            ee_write<uint16_t>(list + j * 2, ((i + j * j) % 8) | (j + 1 == n ? 0x8000 : 0));
        for (unsigned j = 0; j < 8; ++j) {
            ee_write<uint8_t>(base + 256 * j + 0x20, j == i % 8 ? i : i * 17 + j * 47);
            ee_write<uint8_t>(base + 256 * j + 0xbc, i + j);
        }
        for (auto pc : {timer, state, count}) {
            if (!pc) continue;
            std::array<unsigned char, 0x880> before, after;
            std::memcpy(before.data(), ee_ram_ptr(base), before.size());
            uint32_t result;
            if (pc == count) {
                result = moby::moby_group_count(table, group, value).count;
            } else if (pc == timer) {
                result = moby::moby_group_set<moby::Broadcast::Timer, G>(table, group, value).member;
            } else {
                result = static_cast<int32_t>(moby::moby_group_set<moby::Broadcast::State, G>(table, group, value).marker);
            }
            std::memcpy(after.data(), ee_ram_ptr(base), after.size());
            if (hash) hash->add(result, after);
            else {
                std::memcpy(ee_ram_ptr(base), before.data(), before.size());
                if (!ee.call(pc, {group, value})) return 2;
                if (ee.cpu().r32(2) != result || std::memcmp(after.data(), ee_ram_ptr(base), after.size())) ++bad;
            }
        }
    }
    if (!hash) std::printf("%06x / %06x / %06x: %d differences, 4096 per entry\n", timer, state, count, bad);
    return bad != 0;
}
}  // namespace

int main(int argc, char** argv) {
    init_memory();
    constexpr uint64_t expected[] = {0x58368d9de03fe9db, 0x2e715d4d35d89db9, 0x673034a9b78983ba};
    return run_cases(argc, argv, expected, [](EeInterpreter& ee, int game, Fingerprint* hash) {
        if (game == 1) return compare<moby::Rac1>(ee, hash, 0x1abcc0, 0x26e090, 0x26e0e0, 0x26e008);
        if (game == 2) return compare<moby::Rac2>(ee, hash, 0x1fb020, 0x311598, 0x3115e8, 0x311508);
        return compare<moby::Rac3>(ee, hash, 0x21dea0, 0x442aa8, 0, 0);
    });
}
