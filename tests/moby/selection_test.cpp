#include "cases.h"
#include <rac/moby/set_anim.h>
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
template <class G> int compare(EeInterpreter& ee, Fingerprint* hash, uint32_t entry, uint32_t captures) {
    constexpr uint32_t cls = object + 0x1000, sequence = object + 0x2000, sp = object + 0x200;
    using Area = std::array<uint8_t, sp - object>;
    const moby::Moby<G> m(object);
    uint64_t seed = 155;
    auto word = [&]() -> uint32_t { return (seed = seed * 6364136223846793005ull + 1) >> 32; };
    for (unsigned i = 0; i < 256; ++i) {
        ee_write(cls + 0x48 + i * 4, sequence);
        ee_write(sequence + 0x1c + i * 4, sequence + 0x800 + i * 4);
        ee_write(sequence + 0x800 + i * 4, word());
        ee_write(captures + i * 0x800, word());
    }
    int failures = 0, clamp = 0, empty = 0, saved = 0;
    for (int i = 0; i < 8192; ++i) {
        Area initial;
        for (auto& b : initial) b = word();
        const uint32_t set = i % 11 ? word() & 255 : 255;
        const int32_t frame = i % 3 ? int32_t(word() & 255) : int32_t(word());
        const int count = i % 7 ? int(word() & 255) : 0;
        clamp += count - 1 < int(uint8_t((frame < count ? frame : count - 1) + 1));
        empty += count == 0;
        saved += set == 255;
        std::memcpy(&initial[0x24], &cls, sizeof(cls));
        ee_write(sequence + 0x10, (word() << 8) | uint32_t(count));
        auto* const ram = ee_ram_ptr(object);
        std::memcpy(ram, initial.data(), initial.size());
        auto& cpu = ee.cpu();
        cpu.set32(29, sp);
        for (int reg : {16, 17, 31}) {
            cpu.gpr[reg].hi = word();
            cpu.set32(reg, reg == 31 ? -16 : int32_t(word()));
        }
        if constexpr (G::kGame == 1) {
            ee_write(sp - 32, cpu.gpr[16]);
            ee_write(sp - 16, cpu.gpr[31]);
        } else {
            ee_write(sp - 32, cpu.gpr[16].lo);
            ee_write(sp - 24, cpu.gpr[17].lo);
            ee_write(sp - 16, cpu.gpr[31].lo);
        }
        const auto result = moby::moby_set_anim(m, set, frame, captures);
        Area native;
        std::memcpy(native.data(), ram, native.size());
        if (hash) {
            hash->add(native, result.slot, result.sequence, result.root, result.time);
            continue;
        }
        std::memcpy(ram, initial.data(), initial.size());
        if (!ee.call(entry, {object, set, uint32_t(frame)})) return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
        if (std::memcmp(ram, native.data(), native.size()) || cpu.r32(29) != sp ||
            std::memcmp(&cpu.fpr[0], &result.time, sizeof(float)) ||
            (G::kGame != 1 && (cpu.r32(2) != result.slot || cpu.r32(3) != result.sequence || cpu.r32(4) != result.root))) {
            if (++failures <= 2) std::fprintf(stderr, "%06x case %d set %u count %d frame %d\n", entry, i, set, count, frame);
        }
    }
    if (!hash) std::printf("%06x: %d of 8192 differ (%d clamped, %d empty, %d captured)\n", entry, failures, clamp, empty, saved);
    return failures || !clamp || clamp == 8192 || !empty || !saved;
}

static int exercise(EeInterpreter& ee, int g, Fingerprint* hash) {
    switch (g) {
        case 1: return compare<moby::Rac1>(ee, hash, 0x2577c8, 0x18ecc0);
        case 2: return compare<moby::Rac2>(ee, hash, 0x310060, 0x1d1fc0);
        case 3: return compare<moby::Rac3>(ee, hash, 0x441ba0, 0x1f4bc0);
        default: return 2;
    }
}

int main(int argc, char** argv) {
    init_memory();
    if (argc == 1) {
        const moby::Moby<moby::Rac3> m(object);
        const moby::Animation<moby::Rac3> a(m);
        ee_write<uint32_t>(object + 0x24, object + 0x1000);
        ee_write<uint32_t>(object + 0x1048, object + 0x2000);
        ee_write<uint32_t>(object + 0x201c, object + 0x3000);
        ee_write<uint8_t>(object + 0x2010, 1);
        a.elapsed() = 2.0f;
        moby::moby_set_anim(m, 0, 5, 0x600000);
        if (a.key(0) != 0 || a.key(1) != 0 || a.elapsed() != 0.0f) return 1;
    }
    constexpr uint64_t expected[] = {0x4ae759588a167ff6, 0x361988862174bfcc, 0x97f98a56d645b393};
    return run_cases(argc, argv, expected, exercise);
}
