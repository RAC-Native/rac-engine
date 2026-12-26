#include <rac/moby/colour.h>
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

int main(int argc, char** argv) {
    init_memory();
    constexpr uint32_t m = 0x1800000;
    const moby::Moby<moby::ObjectFields> object(m);
    if (argc == 1) {
        const auto p = moby::moby_set_color_packed(object.colour(), 0x87654321, 0x12, 0x34, 0x56);
        if (p.word() != 0x8765432100563412ull || p.word() != object.colour()) return 1;
        moby::moby_set_color_hi(object.colour(), 0xff, 0, 0x1234);
        const auto hi = moby::moby_get_color_hi(object.colour());
        hi.store(m + 0x38, m + 0x3c, m + 0x3c);
        return hi.word != 0x123400ff00563412ull || hi.second() != 0 ||
               ee_read<uint32_t>(m + 0x38) != 255 || ee_read<uint32_t>(m + 0x3c) != 0x34;
    }
    const int g = std::atoi(argv[1]);
    if (argc != 3 || g < 1 || g > 3) return 2;
    std::ifstream f(argv[2], std::ios::binary);
    std::vector<char> image((std::istreambuf_iterator<char>(f)), {});
    if (image.empty() || image.size() > m - 0x100000) return 2;
    std::memcpy(ee_ram_ptr(0x100000), image.data(), image.size());
    EeInterpreter ee;
    constexpr uint32_t at[][3] = {{0x2502d0, 0x2502f0, 0x250320}, {0x307ea8, 0x307ec8, 0x307ef8}, {0x4388e8, 0x438908, 0x438938}};
    uint64_t seed = 41;
    auto random_word = [&] { return seed = seed * 6364136223846793005ull + 1; };
    int errors = 0;
    for (int op = 0; op != 3; ++op) {
        int bad = 0;
        for (int i = 0; i < 4096; ++i) {
            std::array<uint64_t, 64> before, mine;
            for (auto& v : before) v = random_word();
            std::memcpy(ee_ram_ptr(m), before.data(), sizeof(before));
            auto& args = ee.cpu().gpr;
            args[4].lo = m;
            for (int r = 5; r <= 8; ++r) {
                const uint64_t v = random_word();
                args[r].lo = (i & 1) ? v : v & 255;
                if (op == 2) args[r].lo = m + ((i >> (r - 5)) & 1 ? 0x38 : 0x100 + 4 * (r - 5));
            }
            const auto a = args[5].lo, b = args[6].lo, c = args[7].lo;
            uint64_t result;
            if (op == 0) result = moby::moby_set_color_packed(object.colour(), a, b, c, args[8].lo).word();
            else if (op == 1) result = moby::moby_set_color_hi(object.colour(), a, b, c).word();
            else {
                const auto hi = moby::moby_get_color_hi(object.colour());
                hi.store(static_cast<uint32_t>(a), static_cast<uint32_t>(b), static_cast<uint32_t>(c));
                result = hi.second();
            }
            std::memcpy(mine.data(), ee_ram_ptr(m), sizeof(mine));
            std::memcpy(ee_ram_ptr(m), before.data(), sizeof(before));
            if (!ee.call(at[g - 1][op])) return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
            if (result != args[2].lo || std::memcmp(mine.data(), ee_ram_ptr(m), sizeof(mine)) != 0) ++bad;
        }
        std::printf("%06x: %d of 4096 differ\n", at[g - 1][op], bad);
        errors += bad;
    }
    return errors != 0;
}
