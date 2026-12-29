#include <rac/moby/anim_record.h>
#include <rac/moby/layout.h>
#include <rac/ps2/ps2_fpu.h>
#include <rac/ps2/ee_interpreter.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return {}; }
uint32_t hw_read32(uint32_t) { return 0; }
void hw_write32(uint32_t, uint32_t) {}
}  // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;

constexpr uint32_t object = 0x1800000;

template <class G> int compare(EeInterpreter& ee, uint32_t entry, uint32_t step_addr) {
    constexpr uint32_t record = object + 0x100, sp = object + 0x200;
    using Area = std::array<uint8_t, sp - object>;
    const moby::Moby<G> m(object);
    uint64_t seed = 41;
    auto word = [&]() -> uint32_t { return (seed = seed * 6364136223846793005ull + 1) >> 32; };
    int failures = 0, called = 0;
    bool advanced = false, bad = false;
    moby::AnimationStart actual{};
    ee.set_hook(step_addr, [&](EeCpu& cpu) {
        ++called;
        bad |= !advanced || cpu.r32(4) != object || cpu.r32(5) != record || cpu.r32(29) != sp - 16 ||
               cpu.r32(2) != actual.sequence || cpu.r32(3) != actual.key || cpu.fpr[0] != actual.rate;
    });
    for (int i = 0; i < 8192; ++i) {
        Area initial;
        for (auto& b : initial) b = word();
        const uint32_t set = word(), frame = word(), step = (i & 1) ? word() | 1 : 0;
        const int32_t frames = i % 4 == 0 ? 0 : i % 4 == 1 ? i / 4 : int32_t(word());
        const moby::AnimationRecord r(record);
        auto* const ram = ee_ram_ptr(object);
        std::memcpy(ram, initial.data(), initial.size());
        auto& cpu = ee.cpu();
        cpu.set32(29, sp);
        cpu.gpr[31].hi = word();
        cpu.set32(31, -16);  // interpreter return sentinel
        if constexpr (G::kGame == 1) ee_write(sp - 16, cpu.gpr[31]);
        else ee_write(sp - 16, cpu.gpr[31].lo);
        advanced = bad = false;
        called = 0;
        actual = moby::moby_anim_rec_start(m, r, set, frame, frames, step != 0, [&](auto rec, auto start) {
            advanced = true;
            bad |= rec.address() != record || rec.rate() != start.rate;
        });
        Area native;
        std::memcpy(native.data(), ram, native.size());
        std::memcpy(ram, initial.data(), initial.size());
        if (!ee.call(entry, {object, record, set, frame, uint32_t(frames), step}))
            return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
        if (bad || called != int(advanced) || std::memcmp(ram, native.data(), native.size()) ||
            cpu.r32(29) != sp || cpu.r32(2) != actual.sequence || cpu.r32(3) != actual.key || cpu.fpr[0] != actual.rate) {
            if (++failures <= 2) std::fprintf(stderr, "%06x case %d step %x duration %d\n", entry, i, step, frames);
        }
    }
    std::printf("%06x: %d of 8192 differ (4096 steps)\n", entry, failures);
    return failures != 0;
}

int main(int argc, char** argv) {
    init_memory();
    ps2fpu::enter_ee_rounding();
    if (argc == 1) {
        const moby::Moby<moby::Rac2> m(object);
        const moby::AnimationRecord r(object + 0x100);
        moby::moby_anim_rec_start(m, r, 4, 3, 5, false, [](auto, auto) { std::abort(); });
        return r.sequence(1) != 4 || r.key(1) != 3 || r.speed() != 1.0f;
    }
    if (argc != 3) return 2;
    std::ifstream f(argv[2], std::ios::binary);
    std::vector<char> image((std::istreambuf_iterator<char>(f)), {});
    if (image.empty() || image.size() > object - 0x100000) return 2;
    std::memcpy(ee_ram_ptr(0x100000), image.data(), image.size());
    EeInterpreter ee;
    switch (std::atoi(argv[1])) {
        case 1: return compare<moby::Rac1>(ee, 0x24f3e0, 0x24f190);
        case 2: return compare<moby::Rac2>(ee, 0x306e90, 0x306b40);
        case 3: return compare<moby::Rac3>(ee, 0x437108, 0x436d30);
        default: return 2;
    }
}
