#include "cases.h"
#include <rac/moby/layout.h>
#include <rac/moby/world.h>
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
} // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;
namespace {
constexpr uint32_t object = 0x1800000, ids = object + 0x100, out = object + 0x140, stack = object + 0x500;
enum Query { Matrix, Point, Points, Matrices };
struct Sites {
    uint32_t entry[4], matrices, points;
    unsigned width, saved_one;
};

template <class G> int compare(EeInterpreter& ee, Fingerprint* hash, const Sites& s, Query query) {
    const bool single = query == Matrix || query == Point;
    const unsigned saved[] = {s.saved_one, 2, 3, 5};
    const unsigned start[] = {80, 80, 0, 64};
    const unsigned base = start[query], nsave = saved[query];
    const unsigned frame = (base + (nsave + 1) * s.width + 15) / 16 * 16 + 16;
    const uint32_t sp = stack - frame;
    uint64_t seed = 83873;
    auto word = [&]() -> uint32_t { return (seed = seed * 6364136223846793005ull + 1) >> 32; };
    auto scalar = [&]() { return int32_t(word()) * 0x1p-22f; };
    auto vector = [&]() { return math::Vec4{scalar(), scalar(), scalar(), scalar()}; };
    const moby::Moby<G> m(object);
    math::Mat4 joints[8], local_pose[8];
    int32_t n = 0;
    int bad = 0, calls = 0;
    bool args = true;
    ee.clear_hooks();
    // The local pose has its own test. Supply the same local joints to
    // both sides and run every transform on the disc, including W.
    ee.set_hook(query == Points ? s.points : s.matrices, [&](EeCpu& c) {
        ++calls;
        const auto dest = query == Point ? sp : out;
        args &= c.r32(4) == object && int32_t(c.r32(5)) == n && c.r32(6) == (single ? sp + 64 : ids) && c.r32(7) == dest;
        for (int j = 0; j < n; ++j) {
            if (query == Points)
                ee_write(dest + 16 * j, local_pose[j].r[3]);
            else
                for (int k = 0; k < 4; ++k)
                    ee_write(dest + 64 * j + 16 * k, local_pose[j].r[k]);
        }
    });
    for (unsigned i = 0; i < 4096; ++i) {
        n = single ? 1 : int(i % 10) - 1;
        std::array<unsigned char, stack - object + 16> expected;
        for (auto& b : expected) b = word();
        std::memcpy(ee_ram_ptr(object), expected.data(), expected.size());
        for (auto& j : joints)
            for (auto& r : j.r) r = vector();
        std::memcpy(local_pose, joints, sizeof(joints));
        for (int k = 0; k < 3; ++k) ee_write(m.basis() + 16 * k, vector());
        ee_write(m.position(), vector());
        ee_write(object + 44, i % 8 ? scalar() : 0.f);
        std::memcpy(expected.data(), ee_ram_ptr(object), 256);
        auto& cpu = ee.cpu();
        cpu.set32(29, stack);
        for (int j = 16; j < 21; ++j) {
            cpu.gpr[j].lo = word();
            cpu.gpr[j].hi = word();
        }
        cpu.fpr[20] = scalar();
        auto put = [&](uint32_t a, const auto& value, size_t size) {
            std::memcpy(expected.data() + a - object, &value, size);
        };
        put(stack - 16, cpu.fpr[20], 4);
        const uint32_t id = word() % 16;
        if (single) put(sp + 64, id, 4);
        moby::JointMath ops;
        math::Vec4 v[8];
        auto local = [&]() {
            for (int j = 0; j < n; ++j) v[j] = joints[j].r[3];
        };
        switch (query) {
        case Matrix:
            moby::moby_chain_world_one(m, ops, [] {}, joints);
            break;
        case Point:
            put(sp, joints[0], 64);
            moby::moby_chain_point(m, ops, [&]() { return &joints[0].r[3]; }, v);
            break;
        case Points:
            moby::moby_joint_positions(m, n, ops, local, [&](int j) { return v + j; });
            break;
        case Matrices:
            moby::moby_chain_world(m, n, ops, [] {}, [&](int j) { return joints + j; });
            break;
        }
        if (query == Matrix || query == Matrices) put(sp, ops.rotation, 64);
        for (int j = 0; j < n; ++j) {
            if (query == Matrix || query == Matrices) put(out + 64 * j, joints[j], 64);
            else put(out + 16 * j, v[j], 16);
        }
        if (hash) {
            hash->add(expected);
            continue;
        }
        calls = 0;
        args = true;
        const bool ok = single ? ee.call(s.entry[query], {object, id, out}) :
                                 ee.call(s.entry[query], {object, uint32_t(n), ids, out});
        if (!ok) return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
        for (unsigned j = 0; j <= nsave; ++j)
            put(sp + base + j * s.width, cpu.gpr[j == nsave ? 31 : 16 + j], s.width);
        auto* actual = static_cast<const unsigned char*>(ee_ram_ptr(object));
        if (!args || calls != 1 || std::memcmp(expected.data(), actual, expected.size())) {
            if (++bad < 3) {
                unsigned k = 0;
                while (k < expected.size() && expected[k] == actual[k]) ++k;
                std::fprintf(stderr, "case %u: n %d args %d calls %d first +%x\n", i, n, args, calls, k);
            }
        }
    }
    if (!hash) std::printf("%06x: %d of 4096 differ\n", s.entry[query], bad);
    return bad != 0;
}
template <class G> int run(EeInterpreter& ee, Fingerprint* hash, Sites s) {
    int rc = 0;
    for (auto q : {Matrix, Point, Points, Matrices})
        rc |= compare<G>(ee, hash, s, q);
    return rc;
}
} // namespace
static int exercise(EeInterpreter& ee, int g, Fingerprint* hash) {
    switch (g) {
    case 1: return run<moby::Rac1>(ee, hash, {{0x24f728, 0x24f7c8, 0x24f850, 0x24f8f0}, 0x253fa0, 0x253e48, 16, 3});
    case 2: return run<moby::Rac2>(ee, hash, {{0x3072f0, 0x307390, 0x307418, 0x3074b8}, 0x30c158, 0x30c000, 8, 3});
    case 3: return run<moby::Rac3>(ee, hash, {{0x437600, 0x437698, 0x437780, 0x437818}, 0x43ce28, 0x43ccd0, 8, 2});
    default: return 2;
    }
}

int main(int argc, char** argv) {
    init_memory();
    ps2fpu::enter_ee_rounding();
    if (argc == 1) {
        const moby::Moby<moby::Rac2> m(object);
        ee_write(object + 44, 512.f);
        if (moby::joint_scale(m) != 0.5f) return 1;
        // A host multiplication treats exponent 255 as infinity. A
        // position list always uses the EE multiplier for the same bits.
        struct HostScale : moby::ObjectFields {
            static float chain_scale(float a, float b) { return a * b; }
        };
        const moby::Moby<HostScale> host(object);
        ee_write(object + 44, 0x7f800000u);
        if (math::fpu::bits(moby::joint_scale(host)) != 0x7f800000u ||
            math::fpu::bits(moby::joint_scale<false>(host)) != 0x7a800000u) return 1;
    }
    constexpr uint64_t expected[] = {0xd8f93c6ac0189adc, 0xd6ad3668fc140174, 0xd6ad3668fc140174};
    return run_cases(argc, argv, expected, exercise);
}
