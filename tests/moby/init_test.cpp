#include "cases.h"
#include <rac/moby/layout.h>
#include <rac/moby/init.h>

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
constexpr uint32_t object = 0x1800000, model = object + 0x200, seq = model + 0x100, stack = object + 0x800;
using Bytes = std::array<uint8_t, 0x400>;
struct Boundary {
    unsigned called = 0;
    std::array<uint8_t, 256> record{};
    void clear(uint32_t p, uint32_t n) {
        for (uint32_t i = 0; i < n; i += 4)
            ee_write<uint32_t>(p + i, 0);
    }
    template <class G> void frames(moby::Moby<G> m) {
        ++called;
        std::memcpy(record.data(), ee_ram_ptr(m.address()), record.size());
        ee_write<uint32_t>(m.address() + G::kAnim + 0x18, seq + 0x80);
    }
    bool operator==(const Boundary&) const = default;
};

template <class G> int compare(EeInterpreter& ee, Fingerprint* hash, uint32_t entry, uint32_t frames, moby::ClassTables t) {
    const moby::Moby<G> m(object);
    uint64_t seed = 73;
    auto word = [&]() -> uint32_t { return (seed = seed * 6364136223846793005ull + 1) >> 32; };
    int bad = 0;
    Boundary original{};
    ee.set_hook(frames, [&](EeCpu& c) { original.frames(moby::Moby<G>(c.r32(4))); });
    for (unsigned i = 0; i < 4096; ++i) {
        Bytes before, output;
        for (auto& b : before)
            b = word();
        std::memcpy(ee_ram_ptr(object - 16), before.data(), before.size());
        const uint32_t kind = word() % 512, slot = word() % 128;
        ee_write(t.list, object - (word() % 8192) * 0x100);
        ee_write<uint8_t>(t.indices + kind, slot);
        if constexpr (G::kValidateClassId) {
            ee_write<uint16_t>(t.ids + 2 * slot, i % 5 ? kind : 0xffff);
            ee_write(t.fallback + 4 * slot, i & 1 ? word() : 0u);
        }
        ee_write(t.classes + 4 * slot, !G::kValidateClassId && i % 5 == 0 ? 0u : model);
        ee_write(t.updates + 4 * slot, i & 1 ? word() : 0u);
        ee_write(model + 0x40, i & 2 ? word() : 0u);
        ee_write<uint8_t>(model + 0xf, i & 4 ? 3 : 0);
        ee_write<uint8_t>(model + 6, i & 8 ? 1 : 0);
        ee_write<uint8_t>(model + 0xc, i & 16 ? 1 : 2);
        ee_write(model + 0x48, i & 32 ? seq : 0u);
        ee_write<uint8_t>(seq + 0x10, (i >> 6) % 4);
        ee_write<uint8_t>(seq + 0x11, i & 256 ? 0x80 : 0x7f);
        original = {};
        Boundary native{};
        std::memcpy(before.data(), ee_ram_ptr(object - 16), before.size());
        moby::moby_init(m, kind, t, native);
        std::memcpy(output.data(), ee_ram_ptr(object - 16), output.size());
        std::memcpy(ee_ram_ptr(object - 16), before.data(), before.size());
        ee.cpu().set32(29, stack);
        for (int r : {16, 17, 31}) {
            ee.cpu().gpr[r].lo = word();
            ee.cpu().gpr[r].hi = word();
        }
        if (hash) {
            hash->add(output, native.called, native.record);
            continue;
        }
        if (!ee.call(entry, {object, kind}))
            return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
        constexpr unsigned width = G::kValidateClassId ? 8 : 16;
        bool spill = true;
        for (int j = 0; j < 3; ++j) {
            auto& reg = ee.cpu().gpr[j == 2 ? 31 : 16 + j];
            const unsigned p = stack - (G::kValidateClassId ? 32 : 48) + j * width;
            spill &= ee_read<uint64_t>(p) == reg.lo && (width == 8 || ee_read<uint64_t>(p + 8) == reg.hi);
        }
        if (!spill || native != original || std::memcmp(output.data(), ee_ram_ptr(object - 16), output.size())) {
            if (++bad < 4) {
                std::fprintf(stderr, "case %u: spill %d frames %u/%u\n", i, spill, native.called, original.called);
                for (unsigned j = 0; j < output.size(); ++j)
                    if (output[j] != ee_read<uint8_t>(object - 16 + j))
                        std::fprintf(stderr, "  +%x: %02x/%02x\n", j - 16, output[j], ee_read<uint8_t>(object - 16 + j));
            }
        }
    }
    if (!hash) std::printf("%06x: %d of 4096 differ\n", entry, bad);
    return bad != 0;
}
} // namespace
static int exercise(EeInterpreter& ee, int g, Fingerprint* hash) {
    switch (g) {
    case 1:
        return compare<moby::Rac1>(ee, hash, 0x24e930, 0x24ebc0, {0x15ffd8, 0x197bc0, 0x197300, 0x197680});
    case 2:
        return compare<moby::Rac2>(ee, hash, 0x305fe0, 0x3062a8, {0x1b255c, 0x1daf60, 0x1da600, 0x1da9c0, 0x1dad80, 0x1dcf60});
    case 3:
        return compare<moby::Rac3>(ee, hash, 0x435f98, 0x436350, {0x1e009c, 0x1fdc50, 0x1fd200, 0x1fd5c0, 0x1fda70, 0x1ffc50});
    default:
        return 2;
    }
}

int main(int argc, char** argv) {
    init_memory();
    if (argc == 1) {
        Boundary native{};
        moby::moby_init(moby::Moby<moby::Rac2>(object), 10, {model, model + 4, model + 32, model + 64, model + 96, model + 128},
                        native);
        if (ee_read<uint16_t>(object + 0x34) != 7) return 1;
    }
    constexpr uint64_t expected[] = {0xffcad3550b7c6c73, 0x0b187c9202e79033, 0x8edcce73da2dedc9};
    return run_cases(argc, argv, expected, exercise);
}
