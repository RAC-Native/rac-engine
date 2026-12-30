#include "cases.h"
#include <rac/moby/hit_record.h>

#include <array>
#include <bit>

namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return {}; }
uint32_t hw_read32(uint32_t) { return 0; }
void hw_write32(uint32_t, uint32_t) {}
}  // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;
namespace {
constexpr uint32_t base = 0x1800000, sp = base + 0x100;
using Buffer = std::array<uint32_t, 72>;

int exercise(EeInterpreter& ee, int game, Fingerprint* hash) {
    constexpr uint32_t entry[][2] = {{0x259858, 0x259888}, {0x311e60, 0x311e90}, {0x443610, 0x443628}};
    uint64_t seed = 937;
    auto word = [&]() -> uint32_t { return (seed = seed * 6364136223846793005ull + 1) >> 32; };
    int bad = 0;
    for (unsigned directed = 0; directed < 2; ++directed) {
        const auto addr = entry[game - 1][directed];
        int errors = 0;
        for (unsigned i = 0; i < 4096; ++i) {
            Buffer before, result;
            for (auto& x : before) x = word();
            const auto dst = base + 32 + (i & 12);
            const uint32_t sources[] = {0, dst, dst + 16, dst + 32, dst - 16, dst + 48, base + 128, base + 143};
            const auto src = sources[(i >> 4) % std::size(sources)];
            const uint32_t owner = i % 3 ? word() : 0, flags = i % 5 ? word() : 0;
            const auto strength = std::bit_cast<float>(word());
            const EeQuad zero{{word(), word(), word(), word()}};
            ee_write(0, zero);
            std::memcpy(ee_ram_ptr(base), before.data(), sizeof(before));
            EeQuad direction{};
            if (directed)
                direction = moby::hit_rec_direction(moby::HitRecord{dst}, owner, flags, strength, src);
            else
                moby::hit_rec_init({dst}, owner, flags, strength);
            std::memcpy(result.data(), ee_ram_ptr(base), sizeof(result));
            if (std::memcmp(ee_ram_ptr(0), &zero, sizeof(zero)) || result[(dst - base) / 4 + 6] != before[(dst - base) / 4 + 6]) return 1;
            if (directed && dst % 16 == 0 && src >= base) {
                Buffer local = before;
                const auto* v = local.data() + ((src & ~15u) - base) / 4;
                moby::hit_rec_direction(local.data() + (dst - base) / 4, owner, flags, strength, v);
                if (local != result) return 1;
            }
            if (hash) {
                hash->add(result, direction);
                continue;
            }

            std::memcpy(ee_ram_ptr(base), before.data(), sizeof(before));
            auto& c = ee.cpu();
            c.set32(29, sp);
            c.gpr[31].hi = word();
            c.gpr[2] = {word(), word()};
            const auto incoming = c.gpr[2];
            c.fpr[12] = strength;
            if (!ee.call(addr, {dst, owner, flags, src})) return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
            // The first two originals spill the return address around the
            // vector clear. Account for the exact saved slot in the frame.
            if (!directed && game < 3) std::memcpy(&result[(sp - 16 - base) / 4], &c.gpr[31], game == 1 ? 16 : 8);
            const bool regs = directed ? c.r32(3) == 1 && !std::memcmp(&direction, &c.gpr[2], 16)
                                       : game < 3 ? c.r32(2) == dst : !std::memcmp(&incoming, &c.gpr[2], 16);
            if (!regs || c.r32(29) != sp || std::memcmp(ee_ram_ptr(0), &zero, sizeof(zero)) ||
                std::memcmp(ee_ram_ptr(base), result.data(), sizeof(result))) ++errors;
        }
        if (!hash) std::printf("%06x: %d of 4096 differ\n", addr, errors);
        bad += errors;
    }
    return bad != 0;
}
}  // namespace

int main(int argc, char** argv) {
    init_memory();
    g_ee_null_is_ram = true;  // A direction can point at EE address zero.
    constexpr uint64_t expected[] = {0x76e925e1fc3c661e};
    return run_cases(argc, argv, expected, exercise);
}
