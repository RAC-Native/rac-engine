#include "cases.h"
#include <rac/moby/palette.h>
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

static int exercise(EeInterpreter& ee, int g, Fingerprint* hash) {
    constexpr uint32_t m = 0x1800000;
    const auto field = moby::Moby<moby::ObjectFields>(m).colour();
    if (hash) {
        field = 0x800100;
        ee_write(m + 0x10, VUVector{{1, 2, 3, 4}});
        ee_write(m + 0x50, VUVector{{5, 6, 7, 8}});
        const auto v = moby::palette_blend(field, m, 0x10);
        if (v.f[0] != 3 || v.f[1] != 4 || v.f[2] != 5 || v.f[3] != 4) return 1;
    }
    constexpr uint32_t tables[] = {0x17fec0, 0x1c7240, 0x1f17c0};
    constexpr uint32_t entries[] = {0x250350, 0x307f28, 0x438968};
    const uint32_t table = tables[g - 1];
    uint64_t seed = 41;
    auto word = [&] { return (seed = seed * 6364136223846793005ull + 1) >> 32; };
    int errors = 0;
    for (uint32_t lane : {16u, 0u}) {
        if (!lane && g != 1) continue;
        const auto entry = lane ? entries[g - 1] : 0x2503c0;
        int bad = 0, direct = 0;
        for (int i = 0; i < 8192; ++i) {
            const uint32_t a = word() & 255, b = word() & 255, t = i % 4 ? word() & 255 : 0;
            direct += !t;
            field = (word() << 32) | (t << 16) | (b << 8) | a;
            for (const auto addr : {table + a * 64 + lane, table + b * 64 + lane}) {
                VUVector v{};
                for (auto& u : v.u) u = word();
                ee_write(addr, v);
            }
            const auto out = i % 3 ? m + 0x80 : table + a * 64 + lane;
            auto& vu = ee.vu0();
            vu.statusflag = word() & 0xfff;
            vu.macflag = word() & 0xffff;
            for (auto& u : vu.acc.u) u = word();
            for (int r = 1; r <= 3; ++r)
                for (auto& u : vu.vf[r].u) u = word();
            const auto high = word();
            ee.cpu().gpr[3].hi = (high << 32) | word();
            VUState native = vu;
            const auto result = moby::palette_blend(field, table, lane);
            int waits = 0;
            const auto sample = moby::palette_blend(field, table, lane, native, [&] { ++waits; }, ee.cpu().gpr[3].hi);
            if (hash) {
                if (waits != !!t) return 1;
                hash->add(result, native.acc, native.vf, native.macflag, native.statusflag, sample.colour,
                          sample.first, sample.second, sample.weight);
                continue;
            }
            if (!ee.call(entry, {m, out})) return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
            const auto& r = ee.cpu().gpr;
            const bool mismatch = std::memcmp(&result, ee_ram_ptr(out), sizeof(result)) ||
                                  std::memcmp(&vu.acc, &native.acc, sizeof(vu.acc)) ||
                                  std::memcmp(vu.vf.data(), native.vf.data(), sizeof(vu.vf)) ||
                                  vu.macflag != native.macflag || vu.statusflag != native.statusflag ||
                                  waits != !!t || sample.colour != r[4].lo || sample.first != r[1].lo ||
                                  sample.second != r[2].lo || sample.weight != r[3].lo;
            if (mismatch && bad++ < 2)
                std::fprintf(stderr, "%06x case %d blend %u flags %x/%x status %x/%x vf %d acc %d mem %d\n", entry, i, t,
                             vu.macflag, native.macflag, vu.statusflag, native.statusflag,
                             std::memcmp(vu.vf.data(), native.vf.data(), sizeof(vu.vf)),
                             std::memcmp(&vu.acc, &native.acc, sizeof(vu.acc)), std::memcmp(&result, ee_ram_ptr(out), sizeof(result)));
        }
        if (!hash) std::printf("%06x: %d of 8192 differ (%d direct)\n", entry, bad, direct);
        errors += bad;
    }
    return errors != 0;
}

int main(int argc, char** argv) {
    init_memory();
    ps2fpu::enter_ee_rounding();
    constexpr uint64_t expected[] = {0xe6e49ce016cef992};
    return run_cases(argc, argv, expected, exercise);
}
