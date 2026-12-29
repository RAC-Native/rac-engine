#include "cases.h"
#include <rac/moby/layout.h>
#include <rac/moby/spawn.h>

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
constexpr uint32_t object = 0x1800000, vars = object + 0xc00, stack = object + 0x2000;
using Bytes = std::array<uint8_t, 0x1200>;
struct Calls {
    uint32_t reserved = 0, init_at = 0, kind = 0, next = 0;
    bool fail = false, report = false, logged = false;
    template <class G> uint32_t reserve(moby::Moby<G>, uint32_t n) {
        reserved = n;
        return fail ? 0 : vars;
    }
    template <class G> void init(moby::Moby<G> m, uint32_t k) {
        init_at = m.address();
        kind = k;
        next = ee_read<uint8_t>(init_at + 0x120);
        ee_write<uint8_t>(init_at + 0x20, 0);
    }
    void clear(uint32_t p, uint32_t n) {
        for (uint32_t i = 0; i < n; i += 4)
            ee_write<uint32_t>(p + i, 0);
    }
    void exhausted() { logged = report; }
    bool operator==(const Calls&) const = default;
};
struct Sites {
    uint32_t count, spawn, init, report, gp;
};
template <class G> int compare(EeInterpreter& ee, Fingerprint* hash, Sites addr, moby::SpawnPool pool) {
    uint64_t seed = 793;
    auto word = [&]() -> uint32_t { return (seed = seed * 6364136223846793005ull + 1) >> 32; };
    int bad[2] = {};
    Calls original{};
    ee.set_hook(addr.init, [&](EeCpu& c) { original.init(moby::Moby<G>(c.r32(4)), c.r32(5)); });
    ee.set_hook(addr.report, [&](EeCpu&) { original.logged = true; });
    if constexpr (!G::kFixedBytes)
        ee.set_hook(0x438ce8, [&](EeCpu& c) { c.set32(2, original.reserve(moby::Moby<G>(0), c.r32(4))); });
    for (unsigned i = 0; i < 4096; ++i) {
        Bytes before, output;
        for (auto& b : before)
            b = word();
        std::memcpy(ee_ram_ptr(object - 16), before.data(), before.size());
        const uint32_t kind = word() % 512, n = i % 10, size = ((i / 10) % 5) * 64;
        const uint32_t now = i % 7 == 0 ? 0xffffffffu : (i % 7 == 1 ? 0x80000000u : word());
        ee_write(pool.slots.first_dynamic, object);
        ee_write(pool.end, object + 0x100 * n);
        ee_write(pool.slots.frame, now);
        if constexpr (G::kFixedBytes)
            ee_write(pool.variables, vars);
        const uint32_t count = i % 4 ? word() : 0;
        Calls start{};
        start.fail = i % 3 == 0;
        start.report = G::kFixedBytes != 0 || (i & 1);
        if constexpr (!G::kFixedBytes)
            ee_write<uint8_t>(addr.gp - 0x4d18, start.report);
        for (unsigned j = 0; j < n; ++j) {
            const auto p = object + j * 0x100;
            ee_write<uint8_t>(p + 0x20, 0xfc + (word() % 4));
            const uint32_t stamp = now + (word() % 3) - 1;
            ee_write<typename G::ReuseWord>(p + G::kReuseFrame, i % 7 ? stamp : uint64_t(int64_t(int32_t(stamp))));
        }
        std::memcpy(before.data(), ee_ram_ptr(object - 16), before.size());
        for (int spawn = 0; spawn <= 1; ++spawn) {
            auto restore = [&] {
                std::memcpy(ee_ram_ptr(object - 16), before.data(), before.size());
                ee_write(pool.available, count);
            };
            restore();
            Calls native = start;
            uint32_t result = 0;
            if (spawn)
                result = moby::moby_spawn<G>(kind, size, pool, native);
            else
                moby::moby_free_slots_count<G>(pool);
            std::memcpy(output.data(), ee_ram_ptr(object - 16), output.size());
            const auto available = ee_read<uint32_t>(pool.available);
            restore();
            original = start;
            ee.cpu().set32(29, stack);
            for (int r : {16, 17, 18, 19, 20, 31}) {
                ee.cpu().gpr[r].lo = word();
                ee.cpu().gpr[r].hi = word();
            }
            if (hash) {
                hash->add(result, available, output, native.reserved, native.init_at, native.kind, native.next, native.logged);
                continue;
            }
            if (!ee.call(spawn ? addr.spawn : addr.count, {kind, size}, addr.gp))
                return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
            constexpr unsigned width = G::kValidateClassId ? 8 : 16, saves = G::kFixedBytes ? 2 : 6;
            bool spill = true;
            if (spawn)
                for (unsigned j = 0; j < saves; ++j) {
                    auto& reg = ee.cpu().gpr[j + 1 == saves ? 31 : 16 + j];
                    const unsigned p = stack - (saves - j) * width;
                    spill &= ee_read<uint64_t>(p) == reg.lo && (width == 8 || ee_read<uint64_t>(p + 8) == reg.hi);
                }
            if (!spill || native != original || (spawn && ee.cpu().r32(2) != result) ||
                ee_read<uint32_t>(pool.available) != available || std::memcmp(output.data(), ee_ram_ptr(object - 16), output.size())) {
                if (++bad[spawn] < 4)
                    std::fprintf(stderr, "case %u spawn %d spill %d events %d available %x/%x result %x/%x\n", i, spawn, spill,
                                 native == original, available, ee_read<uint32_t>(pool.available), result, ee.cpu().r32(2));
            }
        }
    }
    if (!hash) std::printf("%06x: %d of 4096 differ\n%06x: %d of 4096 differ\n", addr.count, bad[0], addr.spawn, bad[1]);
    return bad[0] || bad[1];
}
} // namespace
static int exercise(EeInterpreter& ee, int g, Fingerprint* hash) {
    switch (g) {
    case 1:
        return compare<moby::Rac1>(ee, hash, {0x24e7a8, 0x24e838, 0x24e930, 0x1eb078, 0x166c00},
                                   {{0x15ffdc, 0x15f5cc}, 0x15ffe0, 0x15ffbc, 0x15ffe8});
    case 2:
        return compare<moby::Rac2>(ee, hash, {0x305e58, 0x305ee8, 0x305fe0, 0x2a6cf0, 0x1aeff0},
                                   {{0x1b2560, 0x1b2088}, 0x1b2564, 0x1b2480, 0x1b256c});
    case 3:
        return compare<moby::Rac3>(ee, hash, {0x435de0, 0x435e70, 0x435f98, 0x4388a8, 0x1dc8b0},
                                   {{0x1e00a0, 0x1dfbc0}, 0x1e00a4, 0x1dffc0, 0});
    default:
        return 2;
    }
}

int main(int argc, char** argv) {
    init_memory();
    if (argc == 1) {
        Calls native{};
        moby::SpawnPool pool{{object, object + 4}, object + 8, object + 12, object + 16};
        ee_write<uint32_t>(pool.slots.first_dynamic, object + 0x100);
        ee_write<uint32_t>(pool.end, object + 0x200);
        ee_write<uint32_t>(pool.variables, vars);
        ee_write<uint8_t>(object + 0x120, 0xff);
        moby::moby_free_slots_count<moby::Rac2>(pool);
        if (ee_read<uint32_t>(pool.available) != 1)
            return 1;
        if (moby::moby_spawn<moby::Rac2>(1, 0, pool, native) != object + 0x100 || ee_read<uint32_t>(pool.available) != 0) return 1;
    }
    constexpr uint64_t expected[] = {0x32d4f1073a80d7f3, 0xcedaeef4715eb8fa, 0xa26540736e81038b};
    return run_cases(argc, argv, expected, exercise);
}
