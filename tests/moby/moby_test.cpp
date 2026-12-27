// tests/moby: rac::moby per game, on a level's worth of made-up mobys that every call changes a little more.
//   moby_test <game>                                     the memory's hash against the one recorded when the run below passed
//   moby_test <game> <image> <address> [calls] [seed]     each call also by the original routine in the image, all the memory compared
#include <rac/moby/mobys.h>
#include <rac/ps2/ee_interpreter.h>
#include <rac/ps2/ps2_fpu.h>

#include <algorithm>
#include <cinttypes>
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

namespace {

struct Random {
    uint64_t s;
    uint32_t next() {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        uint64_t x = s ^ (s >> 33);
        x *= 0xff51afd7ed558ccdull;
        return static_cast<uint32_t>(x >> 32);
    }
    uint32_t below(uint32_t n) { return static_cast<uint32_t>((static_cast<uint64_t>(next()) * n) >> 32); }
    float real(float a, float b) { return a + (b - a) * (static_cast<float>(next() >> 8) / 16777216.0f); }
    bool chance(uint32_t percent) { return below(100) < percent; }
};

// what is the test's: mobys, then a class, roots, blends, sets, nodes, groups' lists
constexpr uint32_t kMobys = 0x01e00000, kCount = 128, kClass = kMobys + 0x8080, kRoots = kClass + 0x380, kBlends = kRoots + 0x400;
constexpr uint32_t kSets = kBlends + 0x400, kNodes = kSets + 0x400, kLists = kNodes + 0x4000, kOut = kLists + 0x1000, kEnd = kOut + 0x40;
constexpr uint32_t kRootCount = 32, kBlendCount = 16, kNodeCount = 256, kGroupCount = 8, kSetCount = 8, kChain = kEnd + 0x100;
constexpr uint32_t kGp[5] = {0, 0x166c00, 0x1aeff0, 0x1dc8b0, 0x22597f};

// the originals; 0: the game has none, or not compared
enum Op { kFree, kTake, kMove, kFirst, kNext, kAdd, kRemove, kUnlink, kRetire, kPlace, kPlaceKept, kByMatrix, kOps };
constexpr const char* kNames[kOps] = {"blocks_free", "blocks_take", "grid_move", "group_first", "group_next", "set_add", "set_remove", "node_unlink", "retire_children",
                                      "place", "place_kept", "place_by_matrix"};
constexpr uint32_t kAt[kOps][4] = {
    {0x250a40, 0x308578, 0x439258, 0x58dba0}, {0x250aa0, 0x3085d8, 0x4392b8, 0x58dc00}, {0x250b20, 0x308658, 0x439330, 0x58dc78},
    {0x2591d0, 0x311658, 0x442b10, 0x592288}, {0x2592b8, 0x311740, 0x442bf8, 0x592370}, {0x25f780, 0x316250, 0x448bd8, 0x597f80},
    {0x25f800, 0x3162d0, 0x448c50, 0x597ff8}, {0x24f608, 0x3070c0, 0x4373d8, 0x587880}, {0x262840, 0x318df8, 0x44b4b8, 0},
    {0x250df8, 0x308938, 0x439610, 0x58df58}, {0x250f98, 0x308ad8, 0x4397b0, 0},        {0, 0, 0, 0x58aed0}};
// the VU0 programs' MPG code in the boot file and how many words (tests/math)
constexpr uint32_t kMpg[5][2] = {{}, {0x10e4cc, 94}, {0x10e9ec, 94}, {0x10f1ac, 96}, {0x10f1ec, 148}};

void send_vu0(uint32_t at, uint32_t n) {
    ee_write<uint64_t>(kChain, (7ull << 28) | ((n * 8 + 8 + 15) / 16));
    ee_write<uint64_t>(kChain + 8, 0);
    ee_write<uint32_t>(kChain + 16, 0);
    for (uint32_t i = 0; i < n * 2 + 3; ++i) ee_write<uint32_t>(kChain + 20 + i * 4, i <= n * 2 ? ee_read<uint32_t>(at + i * 4) : 0);
    ee_vif0_chain(kChain, false);
}

constexpr uint64_t kExpected[5] = {0, 0x9fb8a8ef974d7243, 0xe66aecf2855f4737, 0x507fff7dc9056486, 0x47eefdec3d600782};

// Only the fixture can see the real offset. Any direct access in the service
// would fail to instantiate, including the two different counting rules.
template <class G>
struct WithCounter : G {
    static uint16_t pose_count(uint32_t m) { return ee_read<uint16_t>(m + G::kMoves); }
    static void set_pose_count(uint32_t m, uint16_t v) { ee_write<uint16_t>(m + G::kMoves, v); }

private:
    using G::kMoves;
};

template <class G, class Service = G>
struct Test {
    using M = moby::Mobys<Service>;
    Random r{1};
    uint32_t area = 12;
    struct Call {
        Op op;
        uint64_t a[4];
    };

    static uint32_t any(Random& r) { return kMobys + r.below(kCount) * 0x100; }
    static uint32_t frame_at() { return G::kGame == 1 ? 0x15f5ccu : G::kGame == 2 ? 0x1b2088u : 0x1dfbc0u; }
    static uint32_t spawned_at() { return G::kGame == 1 ? 0x15ffdcu : G::kGame == 2 ? 0x1b2560u : 0x1e00a0u; }
    // (some zeroes and denormals; nothing huge but where it cannot reach the cells: with a radius past the grid the originals write over
    // the memory after it)
    float odd(float a, float b) { return r.chance(1) ? math::vu::flt(r.next() & 0x80ffffff) : r.chance(5) ? (r.chance(50) ? 0.0f : -0.0f) : r.real(a, b); }
    void quad(uint32_t at, float a, float b, float w) {
        for (uint32_t i = 0; i < 3; ++i) ee_write<float>(at + i * 4, odd(a, b));
        ee_write<float>(at + 12, w);
    }
    uint32_t root() { return kRoots + r.below(kRootCount) * 16; }
    // the memory a call may change: the test's, the grid with its blocks and groups, the walk
    static std::vector<std::pair<uint32_t, uint32_t>> parts() {
        return {{kMobys, kEnd - kMobys}, {G::kGrid, G::kGroups + 0x400 - G::kGrid}, {G::kWalk, 12}};
    }

    void world() {
        for (const auto& [at, n] : parts()) std::memset(ee_ram_ptr(at), 0, n);
        area = r.chance(20) ? 2 : r.chance(30) ? 4 : r.chance(50) ? 12 : 20;
        ee_write<uint32_t>(G::kMobysPtr, kMobys);
        ee_write<uint32_t>(G::kLastGroup, kGroupCount - 1 - r.below(2));
        if (G::kGame != 4) ee_write<uint32_t>(frame_at(), r.next()), ee_write<uint32_t>(spawned_at(), any(r));
        for (uint32_t i = 0; i < kRootCount; ++i) quad(kRoots + i * 16, -3000.0f, 3000.0f, odd(0.0f, 15000.0f));
        if (G::kRootTable != 0)
            for (uint32_t i = 0; i < 256; ++i) quad(G::kRootTable + i * 16, -3000.0f, 3000.0f, odd(0.0f, 15000.0f));
        for (uint32_t i = 0; i < 64; ++i) ee_write<uint32_t>(kClass + 0x48 + i * 4, root());
        for (uint32_t i = 0; i < kBlendCount; ++i) {
            const uint32_t b = kBlends + i * 0x20;
            ee_write<uint32_t>(b, root());
            ee_write<uint32_t>(b + 0x10, i == 0 || r.chance(40) ? 0 : kBlends + r.below(i) * 0x20);
            ee_write<float>(b + 0x14, odd(0.0f, 1.0f)), ee_write<float>(b + 0x18, odd(0.0f, 1.0f));
        }
        for (uint32_t i = 0; i < kCount; ++i) {
            const uint32_t m = kMobys + i * 0x100;
            ee_write<uint8_t>(m + 0x20, static_cast<uint8_t>(r.chance(20) ? 0x80 + r.below(0x80) : r.below(0x80)));
            ee_write<uint8_t>(m + 0x21, static_cast<uint8_t>(r.chance(5) ? 0xff : i % kGroupCount));
            ee_write<uint32_t>(m + 0x24, kClass);
            ee_write<uint32_t>(m + G::kCells, 0x80807f7fu);
            ee_write<uint32_t>(m + G::kCollision, r.chance(90) ? 1 : 0);
            ee_write<uint16_t>(m + G::kMoves, static_cast<uint16_t>(r.chance(10) ? 0x7fff : r.next()));
            for (uint32_t k = 0; k < 3; ++k) quad(m + 0xc0 + k * 16, -1.0f, 1.0f, odd(0.0f, 1.0f));
            if (G::kGame == 1) ee_write<uint32_t>(m + 0xac, i);
            pose(m);
        }
        uint32_t list = kLists;
        for (uint32_t g = 0; g < kGroupCount; ++g) {
            const bool none = r.chance(10);
            ee_write<uint32_t>(G::kGroups + g * 4, none ? 0 : list);
            const uint32_t first = list;
            for (uint32_t i = g; i < kCount && !none; i += kGroupCount)
                if (r.chance(60)) ee_write<uint16_t>(list, static_cast<uint16_t>(i)), list += 2;
            if (none) continue;
            if (list == first) ee_write<uint16_t>(list, static_cast<uint16_t>(g)), list += 2;
            ee_write<uint16_t>(list - 2, static_cast<uint16_t>(ee_read<uint16_t>(list - 2) | 0x8000));
        }
        // the nodes: each in one moby's list, or none's
        for (uint32_t i = 0; i < kNodeCount; ++i) {
            const uint32_t n = kNodes + i * 0x40, m = kMobys + (i % 32) * 0x100;
            for (uint32_t k = 0; k < 0x40; k += 4) ee_write<uint32_t>(n + k, r.next());
            ee_write<uint32_t>(n + 8, 0);
            if (r.chance(10)) continue;
            ee_write<uint32_t>(n + 8, ee_read<uint32_t>(m + G::kNodes)), ee_write<uint32_t>(m + G::kNodes, n);
        }
    }
    void pose(uint32_t m) {
        const float size = static_cast<float>(area) * 16.0f;
        ee_write<float>(m + 0x10, odd(0.0f, size)), ee_write<float>(m + 0x14, odd(0.0f, size)), ee_write<float>(m + 0x18, r.chance(2) ? math::vu::flt(r.next()) : odd(-50.0f, 50.0f));
        for (uint32_t k = 0; k < 3; ++k) ee_write<float>(m + G::kAngles + k * 4, odd(-3.2f, 3.2f));
        const uint32_t flags = (r.chance(25) ? 0x100u : 0u) | (r.chance(25) ? 0x8000u : 0u);
        ee_write<uint16_t>(m + 0x34, static_cast<uint16_t>((r.next() & 0x7eff) | flags));
        if (G::kGame == 4) {
            ee_write<uint32_t>(m + 0x40, root());
            ee_write<uint32_t>(m + 0x50, r.chance(50) ? 0 : kBlends + r.below(kBlendCount) * 0x20);
            ee_write<uint8_t>(m + 0x54, static_cast<uint8_t>(r.below(4)));
            ee_write<uint8_t>(m + 0x55, static_cast<uint8_t>(r.next() & 0x5f));  // (0xa0: the game's own work)
            ee_write<float>(m + 0x70, r.real(0.2f, 1.5f));
            return;
        }
        const uint32_t a = r.below(64);
        ee_write<float>(m + 0x2c, r.real(0.2f, 1.5f));
        ee_write<uint8_t>(m + G::kAnim, static_cast<uint8_t>(r.next()));
        ee_write<uint8_t>(m + G::kAnim + 2, static_cast<uint8_t>(r.chance(15) ? 0xff : a));
        ee_write<uint8_t>(m + G::kAnim + 3, static_cast<uint8_t>(r.chance(50) ? a : r.below(64)));
        ee_write<float>(m + G::kAnim + 4, odd(0.0f, 1.0f));
    }

    Call make() {
        const uint32_t m = any(r);
        for (;;) switch (const Op op = static_cast<Op>(r.below(kOps)); op) {
            case kFree: {  // (a run the next take would get, so that nothing of the mobys' is freed)
                const uint32_t n = 1u << r.below(4);
                return {op, {static_cast<uint32_t>(M::blocks_take(static_cast<int32_t>(n))), n}};
            }
            case kTake: {
                if (!r.chance(10)) continue;  // (what it takes is lost)
                return {op, {1u << r.below(4)}};
            }
            case kMove: {
                const uint32_t x = r.below(area), y = r.below(area);
                const uint32_t cells = x | y << 8 | std::min(63u, x + r.below(4)) << 16 | std::min(63u, y + r.below(4)) << 24;
                return {op, {m, r.chance(15) ? static_cast<uint64_t>(moby::kNoCells) : cells}};
            }
            case kFirst: return {op, {kOut, static_cast<uint64_t>(static_cast<int64_t>(r.below(kGroupCount + 2)) - 1), r.below(2), r.below(2)}};
            case kNext: {
                const uint32_t at = ee_read<uint32_t>(G::kWalk + 8);
                return {op, {kOut, at != 0 && r.chance(70) ? at : m, r.below(2), r.below(2)}};
            }
            case kAdd: return {op, {m, kSets + r.below(kSetCount) * 0x40, r.below(31)}};
            case kRemove: {
                const uint32_t set = kSets + r.below(kSetCount) * 0x40, n = ee_read<uint16_t>(set);
                return {op, {n != 0 && r.chance(80) ? kMobys + ee_read<uint16_t>(set + 2 + r.below(n) * 2) * 0x100u : m, set}};
            }
            case kUnlink: {
                const uint32_t i = r.below(kNodeCount), owner = kMobys + (i % 32) * 0x100;
                return {op, {r.chance(90) ? owner : m, r.chance(5) ? 0 : kNodes + i * 0x40}};
            }
            case kRetire: {
                if (G::kGame == 4 || !r.chance(20)) continue;
                const uint32_t last = kMobys + (kCount - 1) * 0x100;  // (its record runs on before the class)
                const uint32_t n = r.below(6);
                for (uint32_t i = 0; i < 6; ++i) {
                    uint32_t c = any(r);
                    if (ee_read<uint32_t>(c + G::kNodes) != 0) c = 0;  // (a node's end is the game's)
                    ee_write<uint32_t>(last + G::kChildren + i * 4, c);
                }
                ee_write<uint32_t>(last + G::kChildCount, n), ee_write<uint32_t>(last + G::kChildrenLive, r.chance(90));
                return {op, {last}};
            }
            case kPlaceKept:
                if (G::kGame == 4) continue;
                [[fallthrough]];
            case kPlace:
                if (r.chance(70)) pose(m);
                return {op, {m}};
            case kByMatrix:
                if (G::kGame != 4) continue;
                if (r.chance(70)) pose(m);
                return {op, {m}};
            default: break;
        }
    }

    static uint64_t run(const Call& c) {
        const auto u = [&](int i) { return static_cast<uint32_t>(c.a[i]); };
        const auto s = [&](int i) { return static_cast<int32_t>(c.a[i]); };
        uint32_t out = 0;
        int32_t v = 0;
        switch (c.op) {
            case kFree: M::blocks_free(u(0), s(1)); break;
            case kTake: return static_cast<uint32_t>(M::blocks_take(s(0)));
            case kMove: M::grid_move(u(0), static_cast<int64_t>(c.a[1])); break;
            case kFirst: v = M::group_first(out, s(1), s(2), s(3)), ee_write<uint32_t>(u(0), out); return static_cast<uint32_t>(v);
            case kNext: v = M::group_next(out, u(1), s(2), s(3)), ee_write<uint32_t>(u(0), out); return static_cast<uint32_t>(v);
            case kAdd: M::set_add(u(0), u(1), s(2)); break;
            case kRemove: M::set_remove(u(0), u(1)); break;
            case kUnlink: M::node_unlink(u(0), u(1)); break;
            case kRetire:  // (as the games retire one with nothing of its own)
                M::retire_children(u(0), [](uint32_t m) {
                    const uint32_t stamp = ee_read<uint32_t>(frame_at()) + 2;
                    ee_write<uint8_t>(m + 0x20, m < ee_read<uint32_t>(spawned_at()) ? 0xfd : 0xfe);
                    if (G::kGame == 1) ee_write<uint64_t>(m + 0x38, static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(stamp))));
                    else ee_write<uint32_t>(m + 0xa0, stamp);
                    M::grid_move(m, moby::kNoCells);
                });
                break;
            case kPlace: M::place(u(0)); break;
            case kPlaceKept:
                if constexpr (G::kGame != 4) M::place_kept(u(0));
                break;
            case kByMatrix:
                if constexpr (G::kGame == 4) M::place_by_matrix(u(0));
                break;
            default: break;
        }
        return 0;
    }

    static void save(std::vector<uint64_t>& to) {
        size_t i = 0;
        for (const auto& [at, n] : parts()) to.resize(std::max(to.size(), i + (n + 7) / 8)), std::memcpy(&to[i], ee_ram_ptr(at), n), i += (n + 7) / 8;
    }
    static void restore(const std::vector<uint64_t>& from) {
        size_t i = 0;
        for (const auto& [at, n] : parts()) std::memcpy(ee_ram_ptr(at), &from[i], n), i += (n + 7) / 8;
    }

    int main(bool original, int calls, uint64_t seed) {
        r.s = seed * 1000003 + G::kGame;
        EeInterpreter ee;
        std::vector<uint64_t> before, mine, theirs;
        uint64_t hash = 0xcbf29ce484222325ull;
        int done[kOps]{}, wrong[kOps]{};
        for (int i = 0; i < calls; ++i) {
            if (i % 1500 == 0) world();
            const Call c = make();
            save(before);
            const uint64_t v = run(c);
            save(mine);
            for (const uint64_t w : mine) hash = (hash ^ w) * 0x100000001b3ull, hash ^= hash >> 29;
            hash = (hash ^ v) * 0x100000001b3ull;
            ++done[c.op];
            const uint32_t at = kAt[c.op][G::kGame - 1];
            if (!original || at == 0) continue;
            restore(before);
            for (int k = 0; k < 4; ++k) ee.cpu().set32(4 + k, static_cast<int32_t>(c.a[k]));
            if (c.op == kMove) ee.cpu().gpr[5].lo = c.a[1];
            if (!ee.call(at, {}, kGp[G::kGame])) return std::printf("%s: the original stopped: %s\n", kNames[c.op], ee.error().c_str()), 1;
            save(theirs);
            const bool answers = c.op == kTake || c.op == kFirst || c.op == kNext;
            if (mine == theirs && (!answers || ee.cpu().r32(2) == v)) continue;
            if (++wrong[c.op] > 2) {
                restore(mine);
                continue;
            }
            std::printf("call %d, %s %" PRIx64 " %" PRIx64 " %" PRIx64 " %" PRIx64 ": %" PRIx64 ", the original's %x\n", i, kNames[c.op], c.a[0], c.a[1], c.a[2], c.a[3], v, ee.cpu().r32(2));
            size_t w = 0;
            int shown = 0;
            for (const auto& [from, n] : parts()) {
                for (uint32_t b = 0; b < n; b += 4) {
                    uint32_t x[3];
                    const std::vector<uint64_t>* of[3] = {&before, &mine, &theirs};
                    for (int k = 0; k < 3; ++k) std::memcpy(&x[k], reinterpret_cast<const char*>(&(*of[k])[w]) + b, 4);
                    if (x[1] != x[2] && shown++ < 8) std::printf("   %x was %08x: %08x, the original's %08x\n", from + b, x[0], x[1], x[2]);
                }
                w += (n + 7) / 8;
            }
            restore(mine);
        }
        uint32_t most = 0, used = 0;
        for (uint32_t i = 0; i < 0x1000; ++i) most = std::max<uint32_t>(most, ee_read<uint8_t>(G::kGrid + i * 4 + 2));
        for (uint32_t i = 0; i < G::kGroups - G::kBlocksUsed; ++i) used += static_cast<uint32_t>(__builtin_popcount(ee_read<uint8_t>(G::kBlocksUsed + i)));
        std::printf("game %d: hash 0x%016" PRIx64 " (at the end %u mobys in a cell at most, %u blocks used)\n", G::kGame, hash, most, used);
        int bad = 0;
        for (int k = 0; k < kOps && original; ++k) {
            if (done[k] != 0) std::printf("  %-16s %6d calls, %s\n", kNames[k], done[k], kAt[k][G::kGame - 1] == 0 ? "not compared" : wrong[k] == 0 ? "the same" : (std::to_string(wrong[k]) + " differ").c_str());
            bad += wrong[k];
        }
        if (original) return bad != 0;
        if (hash != kExpected[G::kGame]) return std::printf("expected 0x%016" PRIx64 "\n", kExpected[G::kGame]), 1;
        return 0;
    }
};

}  // namespace

int main(int argc, char** argv) {
    init_memory();
    ps2fpu::enter_ee_rounding();  // (as the games run this code)
    const int g = argc > 1 ? std::atoi(argv[1]) : 0;
    if (g < 1 || g > 4) return 2;
    const bool original = argc > 3;
    if (original) {
        std::ifstream f(argv[2], std::ios::binary);
        std::vector<char> b((std::istreambuf_iterator<char>(f)), {});
        const uint32_t to = static_cast<uint32_t>(std::strtoul(argv[3], nullptr, 16));
        if (b.empty() || to + b.size() > kMobys) return std::fprintf(stderr, "no image\n"), 2;
        std::memcpy(ee_ram_ptr(to), b.data(), b.size());
        send_vu0(kMpg[g][0], kMpg[g][1]);
    }
    const int calls = argc > 4 ? std::atoi(argv[4]) : 4000;
    const uint64_t seed = argc > 5 ? std::strtoull(argv[5], nullptr, 0) : 1;
    if (argc == 3 && std::strcmp(argv[2], "--accessors") == 0) {
        if (g == 1) return Test<moby::Rac1, WithCounter<moby::Rac1>>{}.main(false, calls, seed);
        if (g == 4) return Test<moby::Deadlocked, WithCounter<moby::Deadlocked>>{}.main(false, calls, seed);
        return 2;
    }
    switch (g) {
        case 1: return Test<moby::Rac1>{}.main(original, calls, seed);
        case 2: return Test<moby::Rac2>{}.main(original, calls, seed);
        case 3: return Test<moby::Rac3>{}.main(original, calls, seed);
        default: return Test<moby::Deadlocked>{}.main(original, calls, seed);
    }
}
