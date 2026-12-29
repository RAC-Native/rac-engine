#include <rac/moby/gap.h>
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
} // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;

int main(int argc, char** argv) {
    constexpr uint32_t m = 0x1800000;
    init_memory();
    ps2fpu::enter_ee_rounding();
    const moby::Moby<moby::ObjectFields> a(m), b(m + 0x100);
    if (argc == 1) {
        ee_write<float>(m, 2048.f);
        ee_write<float>(m + 0xc, 512.f);
        return moby::moby_sphere_gap(a, b) != 1.5f;
    }
    if (argc != 3)
        return 2;
    const int g = std::atoi(argv[1]);
    if (g < 1 || g > 3)
        return 2;
    std::ifstream f(argv[2], std::ios::binary);
    std::vector<char> image((std::istreambuf_iterator<char>(f)), {});
    if (image.empty() || image.size() > m - 0x100000)
        return 2;
    std::memcpy(ee_ram_ptr(0x100000), image.data(), image.size());
    EeInterpreter ee;
    constexpr uint32_t entries[] = {0x250430, 0x31f288, 0x44aa78};
    const auto entry = entries[g - 1];
    uint64_t seed = 702;
    auto random_word = [&]() -> uint32_t { return (seed = seed * 6364136223846793005ull + 1) >> 32; };
    int bad = 0;
    for (unsigned i = 0; i < 4096; ++i) {
        VUVector p{}, q{};
        for (int j = 0; j < 4; ++j) {
            p.f[j] = float(int32_t(random_word())) / 1024.f;
            q.f[j] = i % 5 ? p.f[j] + float(int32_t(random_word())) / 4096.f : p.f[j];
        }
        if (i % 3 == 0)
            p.f[3] = q.f[3] = 0.f;
        ee_write(m, p);
        ee_write(m + 0x100, q);
        auto& vu = ee.vu0();
        vu.macflag = random_word() & 0xffff;
        vu.statusflag = random_word() & 0xfff;
        for (auto& u : vu.acc.u)
            u = random_word();
        for (int r = 1; r < 5; ++r)
            for (auto& u : vu.vf[r].u)
                u = random_word();
        const auto upper = ee.cpu().gpr[1].hi = (uint64_t(random_word()) << 32) | random_word();
        VUState native = vu;
        const auto right = i % 17 ? b : a;
        int sync = 0;
        const auto visible = moby::moby_sphere_gap(a, right, native, [&] { ++sync; }, upper);
        const auto value = moby::moby_sphere_gap(a, right);
        if (!ee.call(entry, {m, right.address()}))
            return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
        if (sync != 1 || std::memcmp(&visible, &value, 4) || std::memcmp(&value, &ee.cpu().fpr[0], 4) ||
            std::memcmp(&p, ee_ram_ptr(m), 16) || std::memcmp(&q, ee_ram_ptr(m + 0x100), 16) ||
            std::memcmp(&vu.acc, &native.acc, 16) || std::memcmp(vu.vf.data(), native.vf.data(), sizeof(vu.vf)) ||
            std::memcmp(&ee.cpu().gpr[1], &native.vf[1], 16) || vu.macflag != native.macflag || vu.statusflag != native.statusflag ||
            std::memcmp(&vu.q, &native.q, 4)) {
            if (++bad < 3)
                std::fprintf(stderr, "case %u: value %a/%a flags %x/%x status %x/%x vf %d\n", i, ee.cpu().fpr[0], value, vu.macflag,
                             native.macflag, vu.statusflag, native.statusflag,
                             std::memcmp(vu.vf.data(), native.vf.data(), sizeof(vu.vf)));
        }
    }
    std::printf("%06x: %d of 4096 differ\n", entry, bad);
    return bad != 0;
}
