#include "cases.h"
#include <rac/moby/layout.h>
#include <rac/moby/anim_time.h>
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
constexpr uint32_t object = 0x1800000, first = object + 0x100, next = first + 64, stack = object + 0x800;
template <class G> int compare(EeInterpreter& ee, Fingerprint* hash, uint32_t entry, unsigned width) {
    uint64_t seed = 1793;
    auto word = [&]() -> uint32_t { return (seed = seed * 6364136223846793005ull + 1) >> 32; };
    int bad = 0;
    unsigned branches = 0;
    const moby::Moby<G> m(object);
    const moby::Animation<G> a(m);
    for (unsigned i = 0; i < 4096; ++i) {
        std::array<unsigned char, 0x200> before;
        for (auto& b : before)
            b = word();
        std::memcpy(ee_ram_ptr(object), before.data(), before.size());
        a.frame(0) = first;
        a.frame(1) = next;
        a.sequence(0) = i & 1 ? 0xff : word() % 64;
        a.sequence(1) = i & 2 ? 0x80 : uint8_t(a.sequence(0));
        a.key(0) = word() % 250 + 2;
        a.key(1) = uint8_t(a.key(0)) + (i % 13 == 0 ? 0 : i & 4 ? -1 : 1); // (the same key: an animation of one frame)
        a.elapsed() = i % 5 == 0 ? (i & 1 ? -0.f : 0.f) : float(int32_t(word())) * (1.f / 1073741824.f);
        if (i % 7 == 0)
            ee_write<int16_t>(first + 4, -32768);
        if (i % 11 == 0)
            ee_write<int16_t>(next + 4, 32767);
        std::memcpy(before.data(), ee_ram_ptr(object), before.size());
        const auto result = moby::moby_anim_time(m);
        branches |= 1u << static_cast<unsigned>(result.step);
        auto& cpu = ee.cpu();
        cpu.set32(29, stack);
        for (int r : {16, 17, 31}) {
            cpu.gpr[r].lo = word();
            cpu.gpr[r].hi = word();
        }
        const auto saved = word();
        std::memcpy(&cpu.fpr[20], &saved, 4);
        const auto sp = stack - (width == 16 ? 64 : 48);
        std::array<unsigned char, 64> spills{};
        for (auto& b : spills)
            b = word();
        std::memcpy(ee_ram_ptr(sp), spills.data(), spills.size());
        if (hash) {
            hash->add(result.step, result.value, result.last_sample);
            if (std::memcmp(before.data(), ee_ram_ptr(object), before.size())) return 1;
            continue;
        }
        if (!ee.call(entry, {object}))
            return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
        for (int j = 0; j < 3; ++j)
            std::memcpy(spills.data() + width * j, &cpu.gpr[j == 2 ? 31 : 16 + j], width);
        std::memcpy(spills.data() + (width == 16 ? 48 : 32), &saved, 4);
        if (std::memcmp(&cpu.fpr[0], &result.value, 4) || int32_t(cpu.r32(4)) != result.last_sample ||
            std::memcmp(spills.data(), ee_ram_ptr(sp), spills.size()) ||
            std::memcmp(before.data(), ee_ram_ptr(object), before.size())) {
            if (++bad < 4)
                std::fprintf(stderr, "case %u: time %a/%a sample %d/%d stack %d\n", i, cpu.fpr[0], result.value, int32_t(cpu.r32(4)),
                             result.last_sample, std::memcmp(spills.data(), ee_ram_ptr(sp), spills.size()));
        }
    }
    if (!hash) std::printf("%06x: %d of 4096 differ, branches %x\n", entry, bad, branches);
    return bad != 0 || branches != 15;
}
} // namespace
static int exercise(EeInterpreter& ee, int g, Fingerprint* hash) {
    switch (g) {
    case 1:
        return compare<moby::Rac1>(ee, hash, 0x24edc8, 16);
    case 2:
        return compare<moby::Rac2>(ee, hash, 0x306448, 8);
    default:
        return 2;
    }
}

int main(int argc, char** argv) {
    init_memory();
    ps2fpu::enter_ee_rounding();
    if (argc == 1) {
        const moby::Moby<moby::Rac2> m(object);
        const moby::Animation<moby::Rac2> a(m);
        a.frame(0) = first;
        ee_write<int16_t>(first + 4, -16);
        if (moby::moby_anim_time(m).value != -1.f) return 1;
    }
    constexpr uint64_t expected[] = {0xd3966eb10fbd7d5f, 0xd3966eb10fbd7d5f};
    return run_cases(argc, argv, expected, exercise);
}
