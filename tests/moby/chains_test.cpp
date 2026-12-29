#include "cases.h"
#include <rac/moby/chains.h>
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
constexpr uint32_t cls = object + 0x200, table = cls + 0x100, lists = table + 0x100, ids = lists + 0x400;
constexpr uint32_t spr = 0x70000000, out = ids + 0x80;

template <size_t N> using Bytes = std::array<uint8_t, N>;
template <size_t N> void save(Bytes<N>& bytes, uint32_t addr) {
    std::memcpy(bytes.data(), ee_ram_ptr(addr), N);
}
template <size_t N> void load(const Bytes<N>& bytes, uint32_t addr) {
    std::memcpy(ee_ram_ptr(addr), bytes.data(), N);
}
template <size_t N> bool different(const Bytes<N>& bytes, uint32_t addr) {
    return std::memcmp(bytes.data(), ee_ram_ptr(addr), N) != 0;
}

template <class G> int compare(EeInterpreter& ee, Fingerprint* hash, uint32_t matrices, uint32_t points, uint32_t evaluate, uint32_t mask) {
    const moby::Moby<G> m(object);
    const moby::JointMask joints(mask);
    uint64_t seed = 752;
    auto word = [&]() -> uint32_t { return (seed = seed * 6364136223846793005ull + 1) >> 32; };
    ee_write(object + 0x24, cls);
    ee_write(cls + 0x1c, table);
    for (unsigned i = 0; i < 16; ++i) ee_write(table + 4 + 4 * i, lists + 64 * i);
    Bytes<0x120> before, after{};
    Bytes<0x420> initial, result;
    Bytes<0x4000> pose, copied;
    int failures[2]{}, called = 0;
    bool bad = false;
    ee.set_hook(evaluate, [&](EeCpu& cpu) {
        ++called;
        bad |= cpu.r32(4) != object || cpu.r32(5) != mask || different(after, mask - 16);
    });
    for (int i = 0; i < 8192; ++i) {
        const int32_t count = i % 9 == 0 ? 0 : 1 + word() % 16;
        for (unsigned j = 0; j < 16; ++j) {
            ee_write(ids + 4 * j, word() % 16);
            const auto chain = lists + j * 64;
            ee_write<uint16_t>(chain, word() % 17);
            for (unsigned k = 0; k < 16; ++k)
                ee_write<uint8_t>(chain + 4 + k, i % 11 ? word() % 112 : 0);
        }
        for (auto& b : before) b = word();
        for (auto& b : initial) b = word();
        for (auto& b : pose) b = word();
        const uint32_t dst = i % 5 == 0 ? spr + 16 : out + (i % 16);
        load(before, mask - 16);
        load(initial, out - 16);
        load(pose, spr);
        called = 0;
        bad = false;
        auto capture = [&](auto obj, auto selected, auto summary) {
            bad |= summary.table != table || obj.address() != object || selected.address() != mask;
            save(after, mask - 16);
            --called;
        };
        moby::ChainResult result_info{};
        if (i & 1)
            result_info = moby::moby_chain_matrices<moby::ChainOutput::Position>(m, count, ids, dst, joints, capture);
        else
            result_info = moby::moby_chain_matrices<moby::ChainOutput::Matrix>(m, count, ids, dst, joints, capture);
        save(copied, spr);
        save(result, out - 16);
        if (hash) {
            if (bad || called != -1) return 1;
            hash->add(after, result, copied, result_info.source, result_info.destination, result_info.count);
            continue;
        }
        load(before, mask - 16);
        load(initial, out - 16);
        load(pose, spr);
        const auto entry = i & 1 ? points : matrices;
        if (!ee.call(entry, {object, uint32_t(count), ids, dst}))
            return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
        bad |= ee.cpu().r32(2) != result_info.destination || ee.cpu().r32(4) != result_info.source ||
               ee.cpu().r32(3) != mask + 0x80 + result_info.count;
        if (bad || called || different(after, mask - 16) || different(result, out - 16) || different(copied, spr)) {
            if (++failures[i & 1] <= 2) std::fprintf(stderr, "%06x case %d chains %d\n", entry, i, count);
        }
    }
    if (!hash) std::printf("%06x: %d of 4096 differ\n%06x: %d of 4096 differ\n", matrices, failures[0], points, failures[1]);
    return failures[0] || failures[1];
}

static int exercise(EeInterpreter& ee, int g, Fingerprint* hash) {
    switch (g) {
        case 1: return compare<moby::Rac1>(ee, hash, 0x253fa0, 0x253e48, 0x254108, 0x196e00);
        case 2: return compare<moby::Rac2>(ee, hash, 0x30c158, 0x30c000, 0x30c2c0, 0x1da0c0);
        case 3: return compare<moby::Rac3>(ee, hash, 0x43ce28, 0x43ccd0, 0x43cf90, 0x1fccc0);
        default: return 2;
    }
}

int main(int argc, char** argv) {
    init_memory();
    if (argc == 1) {
        ee_write(object + 0x24, cls);
        ee_write(cls + 0x1c, table);
        ee_write(table + 4, lists);
        ee_write<uint16_t>(lists, 2);
        ee_write<uint8_t>(lists + 4, 1);
        ee_write<uint8_t>(lists + 5, 6);
        ee_write(ids, 0u);
        const moby::Moby<moby::Rac2> m(object);
        const moby::JointMask mask(out + 0x100);
        moby::moby_chain_matrices<moby::ChainOutput::Position>(m, 1, ids, out, mask, [](auto, auto, auto) {
            ee_write(spr + 6 * 64 + 48, 123u);
        });
        if (ee_read<uint32_t>(out) != 123 || ee_read<uint8_t>(mask.address() + 1) != 1 ||
            ee_read<uint8_t>(mask.address() + 6) != 255 || ee_read<uint8_t>(mask.address() + 127) != 7) return 1;
    }
    constexpr uint64_t expected[] = {0x0e15dbc5b2b71927, 0x0e15dbc5b2b71927, 0x0e15dbc5b2b71927};
    return run_cases(argc, argv, expected, exercise);
}
