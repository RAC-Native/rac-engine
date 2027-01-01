#include "cases.h"
#include <rac/moby/queries.h>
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
int compare(EeInterpreter& ee, Fingerprint* hash, uint32_t range, uint32_t filter, uint32_t find, uint32_t gp) {
    constexpr uint32_t pool = 0x1800100, last = pool + 0x300;
    constexpr uint32_t pointers[] = {0, pool - 0x100, pool, pool + 0x100, last, last + 0x100};
    constexpr uint16_t classes[] = {0, 499, 500, 501, 502, 503, 540, 541, 0xffff, 0x81f6};
    int bad = 0;
    for (unsigned i = 0; i < 4096; ++i) {
        const auto address = pointers[i % 6];
        const auto end = pool + ((i / 6) % 4) * 256;
        ee_write(G::kMobysPtr, pool);
        ee_write(G::kMobysPtr + 4, end);
        ee_write(G::kMobysPtr + 8, last);
        if (address) ee_write(address + G::kHitSlot + 2, classes[(i / 6) % 10]);
        for (int j = 0; j < 3; ++j) ee_write<int16_t>(pool + j * 256 + 0xb2, int(i) - 2048 + j % 2);
        const int32_t uid = int(i) - 2048 + int(i % 5) - 1;
        const moby::Moby<G> m(address);
        auto arg = address;
        const auto in = moby::moby_in_range_class_500(m, pool, last, arg);
        const auto pass = moby::moby_not_crate_or_1f6(m, pool, last);
        const auto match = moby::moby_find_uid(pool, end, uid);
        if (hash) {
            hash->add(in, arg, pass, match.object, match.cursor);
            continue;
        }
        if (!ee.call(range, {address}, gp)) return 2;
        if (ee.cpu().r32(2) != in || ee.cpu().r32(4) != (gp ? address : arg)) ++bad;
        if (!ee.call(filter, {address}, gp)) return 2;
        if (ee.cpu().r32(2) != pass) ++bad;
        if (!ee.call(find, {i, uint32_t(uid)}, gp)) return 2;
        if (ee.cpu().r32(2) != match.object || ee.cpu().r32(3) != match.cursor || ee.cpu().r32(4) != end) ++bad;
    }
    if (!hash) std::printf("%06x / %06x / %06x: %d differences, 4096 per entry\n", range, filter, find, bad);
    return bad != 0;
}
}  // namespace

int main(int argc, char** argv) {
    init_memory();
    constexpr uint64_t expected[] = {0xb6b21e4d9ac50235, 0xb6b21e4d9ac50235, 0xb6b21e4d9ac50235};
    return run_cases(argc, argv, expected, [](EeInterpreter& ee, int game, Fingerprint* hash) {
        if (game == 1) return compare<moby::Rac1>(ee, hash, 0x25e3b8, 0x25e368, 0x2851c0, 0x166c00);
        if (game == 2) return compare<moby::Rac2>(ee, hash, 0x315368, 0x315318, 0x34f128, 0x1aeff0);
        return compare<moby::Rac3>(ee, hash, 0x447ca0, 0x447c40, 0x4a0230, 0);
    });
}
