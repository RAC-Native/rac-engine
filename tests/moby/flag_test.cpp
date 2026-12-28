#include <rac/moby/layout.h>
#include <rac/moby/flag.h>
#include <rac/ps2/ee_interpreter.h>
#include <rac/ps2/ps2_fpu.h>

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
namespace {
constexpr uint32_t object = 0x1800000, record = object + 0x100;
template <class G> int compare(EeInterpreter& ee, uint32_t entry) {
    const moby::Moby<G> m(object);
    uint64_t seed = 9077;
    auto word = [&]() -> uint32_t { return (seed = seed * 6364136223846793005ull + 1) >> 32; };
    int bad = 0;
    unsigned branches = 0;
    for (unsigned i = 0; i < 4096; ++i) {
        for (unsigned j = 0; j < 0x140; j += 4) ee_write(object + j, word());
        m.collision() = i % 4 ? record : 0;
        const uint32_t value = i % 4 == 1 ? 0 : i % 4 == 2 ? 0x80000000u : word();
        ee_write(record + 8, value);
        branches |= 1u << (i % 4);
        std::array<unsigned char, 0x140> before;
        std::memcpy(before.data(), ee_ram_ptr(object), before.size());
        uint32_t raw = word();
        ee.cpu().set32(3, raw);
        const auto result = moby::moby_coll_flag8(m, raw);
        const auto flag = moby::moby_coll_flag8(m);
        if (!ee.call(entry, {object})) return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
        if (result != int32_t(ee.cpu().r32(2)) || raw != ee.cpu().r32(3) || flag != result ||
            std::memcmp(before.data(), ee_ram_ptr(object), before.size()))
            ++bad;
    }
    std::printf("%06x: %d of 4096 differ\n", entry, bad);
    return bad || branches != 15;
}
} // namespace
int main(int argc, char** argv) {
    init_memory();
    if (argc == 1) {
        const moby::Moby<moby::Rac2> m(object);
        uint32_t raw = 42;
        m.collision() = 0;
        if (moby::moby_coll_flag8(m, raw) || raw != 42) return 1;
        m.collision() = record;
        ee_write(record + 8, 0x80000000u);
        return moby::moby_coll_flag8(m) != 1;
    }
    if (argc != 3)
        return 2;
    std::ifstream f(argv[2], std::ios::binary);
    std::vector<char> image((std::istreambuf_iterator<char>(f)), {});
    if (image.empty() || image.size() > object - 0x100000)
        return 2;
    std::memcpy(ee_ram_ptr(0x100000), image.data(), image.size());
    EeInterpreter ee;
    switch (std::atoi(argv[1])) {
    case 1: return compare<moby::Rac1>(ee, 0x259830);
    case 2: return compare<moby::Rac2>(ee, 0x311e38);
    case 3: return compare<moby::Rac3>(ee, 0x4435e8);
    default: return 2;
    }
}
