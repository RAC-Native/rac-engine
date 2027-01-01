#include "cases.h"
#include <rac/moby/advance.h>
#include <rac/moby/layout.h>
#include <rac/math/fpu.h>
#include <rac/ps2/ps2_fpu.h>

#include <algorithm>
#include <string>

namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return {}; }
uint32_t hw_read32(uint32_t) { return 0; }
void hw_write32(uint32_t, uint32_t) {}
}  // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;

namespace {
struct Arithmetic {
    float advance(float t, float speed, float rate) const { return add(t, mul(speed, rate)); }
    float add(float a, float b) const { return math::fpu::add(a, b); }
    float sub(float a, float b) const { return math::fpu::sub(a, b); }
    float mul(float a, float b) const { return math::fpu::mul(a, b); }
    float div(float a, float b) const { return math::fpu::div(a, b); }
    int32_t truncate(float f) const { return math::fpu::to_int(f); }
};
struct Sites {
    uint32_t entry, refresh, event, counter, gp;
};
template <class G> int compare(EeInterpreter& ee, Fingerprint* hash, Sites s) {
    constexpr uint32_t m = 0x1800000, cls = m + 256, anim = m + 512, keys = m + 768, a = m + G::kAnim;
    ee_write(m + 0x24, cls);
    ee_write(cls + 0x48, anim);
    ee_write(cls + 0x4c, anim);
    ee_write<uint8_t>(anim + 0x10, 4);
    ee_write<uint8_t>(anim + 0x12, 3);
    for (unsigned j = 0; j < 4; ++j) {
        ee_write(anim + 0x1c + j * 4, keys + 4 * j);
        ee_write(keys + 4 * j, (j + 1) * 0.25f);
        ee_write(anim + 0x2c + j * 4, (j * 17 + 3) * 65536 + j + 1);
    }
    unsigned action = 0;
    ee.set_hook(s.refresh, [&](EeCpu& c) { action = c.r32(4) == m ? 1 : 99; });
    ee.set_hook(s.event, [&](EeCpu& c) { action = c.r32(6) == m && !c.r32(5) ? 2 + c.r32(4) : 99; });
    constexpr float speeds[] = {-4, -1, 0, 0.25f, 1, 2, 5};
    constexpr float times[] = {0, 0.25f, 0.5f, 0.749f, 0.751f, 0.875f, 1};
    constexpr unsigned sounds[] = {0xffff, 0x3ffff, 0xff01, 0x30004, 0};
    uint32_t seed = 1342;
    for (unsigned i = 0; i < 8192; ++i) {
        auto r = (seed = seed * 1664525u + 1013904223);
        ee_write(s.counter, r & 3);
        ee_write(anim + 0x18, i & 1 ? 0.5f : 0.0f);
        const auto key = (r >> 8) % 4;
        ee_write(a, key | (((key + 1) % 4) << 8) | ((r & 16) ? 0x1000000 : 0));
        ee_write(a + 4, times[(r >> 16) % 7]);
        ee_write(a + 8, speeds[i % 7]);
        ee_write(a + 12, float((r >> 11) % 5) * 0.25f);
        ee_write(a + 0x18, keys + key * 4);
        ee_write(a + 0x1c, keys + ((key + 1) % 4) * 4);
        ee_write(a + 0x20, 0xffffu);
        ee_write(a + 0x2c, sounds[i % 5]);
        ee_write<uint8_t>(m + 0x7e, r >> 24);
        std::array<uint8_t, 256> before, after;
        std::memcpy(before.data(), ee_ram_ptr(m), 256);
        auto step = moby::moby_anim_advance(moby::Moby<G>(m), s.counter, Arithmetic{});
        const auto expected = unsigned(step.action) + step.event;
        std::memcpy(after.data(), ee_ram_ptr(m), 256);
        std::memcpy(ee_ram_ptr(m), before.data(), 256);
        if (hash) {
            hash->add(after, expected);
            continue;
        }
        action = 0;
        if (!ee.call(s.entry, {m}, s.gp)) return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
        if (action != expected || std::memcmp(after.data(), ee_ram_ptr(m), 256))
            return std::fprintf(stderr, "%06x case %u action %u/%u\n", s.entry, i, expected, action), 1;
    }
    if (!hash) std::printf("%06x 8192 matched\n", s.entry);
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    init_memory();
    ps2fpu::enter_ee_rounding();
    constexpr uint64_t expected[] = {0xe7c3cb7093454180, 0x467c5f3007959f76, 0x570f8f29003a442e};
    return run_cases(argc, argv, expected, [](EeInterpreter& ee, int game, Fingerprint* hash) {
        if (game == 1) return compare<moby::Rac1>(ee, hash, {0x250480, 0x24ec80, 0x28dbe8, 0x15f5cc, 0x166c00});
        if (game == 2) return compare<moby::Rac2>(ee, hash, {0x307f98, 0x306368, 0x355780, 0x1b2088, 0x1aeff0});
        return compare<moby::Rac3>(ee, hash, {0x4389d8, 0x436410, 0x4a7200, 0x1dfbc0, 0x1dc8b0});
    });
}
