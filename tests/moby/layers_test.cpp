#include "cases.h"
#include <rac/moby/layers.h>
#include <rac/moby/layout.h>

#include <algorithm>
#include <string>

namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return {}; }
uint32_t hw_read32(uint32_t) { return 0; }
void hw_write32(uint32_t, uint32_t) {}
}  // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;

namespace {
struct Sites {
    uint32_t take, release, link, pool, output;
};
template <class G> int compare(EeInterpreter& ee, Fingerprint* hash, Sites s) {
    constexpr uint32_t m = 0x1800000, cls = m + 0x200, table = m + 0x300, chain = m + 0x800;
    constexpr uint32_t slot = m + 0x100, node = m + 0x140, stack = m + 0x2000;
    const moby::Moby<G> object(m);
    ee_write(m + 0x24, cls);
    ee_write(cls + 0x1c, table);
    ee_write(table, 8u);
    for (unsigned j = 0; j < 256; ++j) ee_write(table + 4 + j * 4, chain + j);
    for (auto pc : {s.take, s.release, s.link}) {
        for (unsigned i = 0; i < 4096; ++i) {
            const auto arg = pc == s.release ? slot : (i & 255);
            const auto third = pc == s.link ? node : i * 0x80;
            const auto prepare = [&] {
                std::memset(ee_ram_ptr(s.pool - 16), 0xab, 0x460);
                std::memset(ee_ram_ptr(node), i, 64);
                std::memset(ee_ram_ptr(chain), i >> 4, 0x300);
                ee_write<uint8_t>(node + 1, i % 3 == 0 ? 2 : 0);
                ee_write(m + G::kNodes, i % 7 ? s.pool : 0u);
                ee_write(m + G::kAnim + 0x10, i % 5 ? s.pool : 0u);
                ee_write(slot, i % 7 ? s.pool + 64 * (i % 6) : 0u);
                for (unsigned j = 0; j < G::kLayerCount; ++j) {
                    const auto rec = s.pool + 64 * j;
                    ee_write<uint8_t>(rec + 4, j < i % (G::kLayerCount + 1));
                    ee_write(rec + 0x1c, j < 4 ? rec + 64 : 0u);
                }
            };
            auto memory = [&] {
                std::array<uint8_t, 0x660> bytes;
                std::memcpy(bytes.data(), ee_ram_ptr(m), 0x200);
                std::memcpy(bytes.data() + 0x200, ee_ram_ptr(s.pool - 16), 0x460);
                return bytes;
            };
            prepare();
            uint32_t result = 0;
            if (pc == s.take)
                result = moby::layer_take(object, arg, {s.pool, G::kExternalLayerOutput ? third : s.output}).record;
            if (pc == s.release)
                moby::layer_release(object, slot, [](uint32_t a, uint32_t) { std::memset(ee_ram_ptr(a), 0, 64); });
            if (pc == s.link) result = moby::node_link(object, arg, node).result;
            const auto output = memory();
            if (hash) {
                hash->add(result, output);
                continue;
            }
            prepare();
            ee.cpu().set32(29, stack);
            if (!ee.call(pc, {m, arg, third})) return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
            if (output != memory() || (pc != s.release && ee.cpu().r32(2) != result))
                return std::fprintf(stderr, "%x case %u result %x/%x\n", pc, i, result, ee.cpu().r32(2)), 1;
        }
        if (!hash) std::printf("%06x 4096 matched\n", pc);
    }
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    init_memory();
    constexpr uint64_t expected[] = {0x49ed5631fbf7763e, 0xa3cf6dfd1385eb31, 0xc9ebe09add1d4020};
    return run_cases(argc, argv, expected, [](EeInterpreter& ee, int game, Fingerprint* hash) {
        if (game == 1) return compare<moby::Rac1>(ee, hash, {0x24f028, 0x24f0e8, 0x24f590, 0x18eb40, 0x186d40});
        if (game == 2) return compare<moby::Rac2>(ee, hash, {0x3069d8, 0x306a98, 0x307048, 0x1d1e40, 0x1ca040});
        return compare<moby::Rac3>(ee, hash, {0x436bd8, 0x436c90, 0x437350, 0x1f47c0, 0});
    });
}
