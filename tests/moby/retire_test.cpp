#include "cases.h"
#include <rac/moby/layout.h>
#include <rac/moby/lifetime.h>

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
constexpr uint32_t object = 0x1800000, allocation = object + 0x200, nodes = object + 0x400, stack = object + 0x800;
using Bytes = std::array<uint8_t, 0x600>;
struct Call {
    unsigned kind, a, b;
    bool operator==(const Call&) const = default;
};
struct Boundary {
    std::vector<Call> events;
    moby::NodePool pool;
    moby::NodePool node_pool() { return pool; }
    void release(uint32_t p) { events.push_back({1, p, ee_read<uint32_t>(object + 0x68)}); }
    void remove(uint32_t m, uint32_t n) {
        events.push_back({2, m, n});
        ee_write(m + 0x54, ee_read<uint32_t>(n + 8));
    }
    template <class G> void unlink(moby::Moby<G> m, uint32_t n) { remove(m.address(), n); }
    template <class G> void move_grid(moby::Moby<G> m, uint32_t rect, uint32_t) { events.push_back({3, m.address(), rect}); }
};

template <class G> int compare(EeInterpreter& ee, Fingerprint* hash, uint32_t entry, uint32_t grid, uint32_t frame) {
    const moby::Moby<G> m(object);
    const moby::ObjectPool pool{G::kMobysPtr + 4, frame};
    uint64_t seed = 873;
    auto word = [&]() -> uint32_t { return (seed = seed * 6364136223846793005ull + 1) >> 32; };
    int bad = 0;
    Boundary original{}, native{};
    native.pool = {allocation, 4};
    ee.set_hook(grid, [&](EeCpu& c) { original.events.push_back({3, c.r32(4), c.r32(5)}); });
    if constexpr (G::kReclaimOnRetire) {
        ee_write(0x1e00b0, native.pool.first);
        ee_write(0x1e00b4, native.pool.count);
        ee.set_hook(0x438e58, [&](EeCpu& c) { original.release(c.r32(4)); });
        ee.set_hook(0x4373d8, [&](EeCpu& c) { original.remove(c.r32(4), c.r32(5)); });
    }
    constexpr uint32_t blocks[] = {0, allocation - 64, allocation, allocation + 3 * 64, allocation + 4 * 64, 0x80000000u};
    for (unsigned i = 0; i < 4096; ++i) {
        Bytes before, output;
        for (auto& b : before)
            b = word();
        std::memcpy(ee_ram_ptr(object - 16), before.data(), before.size());
        ee_write(pool.first_dynamic, object + ((i % 5) - 2u) * 0x100u);
        ee_write(frame, i % 7 == 0 ? 0xffffffffu : (i % 7 == 1 ? 0x7fffffffu : word()));
        if constexpr (G::kReclaimOnRetire) {
            ee_write(object + 0x68, blocks[i % 6]);
            const unsigned count = (i / 6) % 4;
            ee_write(object + 0x54, count ? nodes : 0u);
            for (unsigned j = 0; j < count; ++j)
                ee_write(nodes + 64 * j + 8, j + 1 == count ? 0u : nodes + 64 * (j + 1));
        }
        original.events.clear();
        native.events.clear();
        std::memcpy(before.data(), ee_ram_ptr(object - 16), before.size());
        moby::moby_retire(m, pool, native);
        std::memcpy(output.data(), ee_ram_ptr(object - 16), output.size());
        std::memcpy(ee_ram_ptr(object - 16), before.data(), before.size());
        ee.cpu().set32(29, stack);
        ee.cpu().gpr[16].lo = word();
        ee.cpu().gpr[31].hi = word();
        const uint64_t s0 = ee.cpu().gpr[16].lo, hi = ee.cpu().gpr[31].hi;
        ee_write<uint64_t>(stack - 8, 0x1234);
        if (hash) {
            hash->add(output, uint32_t(native.events.size()));
            for (const auto& event : native.events) hash->add(event.kind, event.a, event.b);
            continue;
        }
        if (!ee.call(entry, {object}))
            return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
        const auto ra = ee.cpu().gpr[31].lo;
        const bool spill =
            ee_read<uint64_t>(stack - 16) == (G::kReclaimOnRetire ? s0 : ra) &&
            ee_read<uint64_t>(stack - 8) == (G::kReclaimOnRetire ? ra : (sizeof(typename G::ReuseWord) == 8 ? hi : 0x1234));
        if (!spill || native.events != original.events || std::memcmp(output.data(), ee_ram_ptr(object - 16), output.size())) {
            if (++bad < 4)
                std::fprintf(stderr, "case %u: spill %d events %zu/%zu state %02x/%02x\n", i, spill, native.events.size(),
                             original.events.size(), output[0x30], ee_read<uint8_t>(object + 0x20));
        }
    }
    if (!hash) std::printf("%06x: %d of 4096 differ\n", entry, bad);
    return bad != 0;
}
} // namespace
static int exercise(EeInterpreter& ee, int g, Fingerprint* hash) {
    switch (g) {
    case 1:
        return compare<moby::Rac1>(ee, hash, 0x24eb68, 0x250b20, 0x15f5cc);
    case 2:
        return compare<moby::Rac2>(ee, hash, 0x306250, 0x308658, 0x1b2088);
    case 3:
        return compare<moby::Rac3>(ee, hash, 0x436220, 0x439330, 0x1dfbc0);
    default:
        return 2;
    }
}

int main(int argc, char** argv) {
    init_memory();
    if (argc == 1) {
        Boundary native{};
        ee_write<uint32_t>(object + 0x100, object);
        ee_write<uint32_t>(object + 0x104, 44);
        moby::moby_retire(moby::Moby<moby::Rac2>(object), {object + 0x100, object + 0x104}, native);
        if (ee_read<uint32_t>(object + 0xa0) != 46 || ee_read<uint8_t>(object + 0x20) != 0xfe) return 1;
    }
    constexpr uint64_t expected[] = {0x3870110bb1982930, 0x70848f40b4ddbc7e, 0x3c3368b8453c9b42};
    return run_cases(argc, argv, expected, exercise);
}
