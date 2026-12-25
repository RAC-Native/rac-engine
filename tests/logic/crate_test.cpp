// crate_test game-number raw-image base-hex [case-count]
// Inputs and the callees' replies are synthetic. The EE runs the actual
// settlement body.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <rac/logic/crate_fields.h>
#include <rac/ps2/ee_interpreter.h>
#include <rac/ps2/ee_journal.h>
#include <rac/ps2/ps2_fpu.h>
#include <random>
#include <vector>

namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return {}; }
uint32_t hw_read32(uint32_t) { return 0; }
void hw_write32(uint32_t, uint32_t) {}
} // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;
namespace {
constexpr uint32_t kArea = 0x1800000, kStack = kArea + 0x2000, kEnd = kStack + 0x100;
constexpr uint32_t kPath = kArea + 0x1400;
constexpr uint32_t object(unsigned n) { return kArea + 0x100 + n * 0x100; }
constexpr uint32_t data(unsigned n) { return kArea + 0x800 + n * 0x180; }
struct Entry {
    uint32_t settle, end, frame, gp, slots, paths, hit;
    uint32_t random, angle, retire, ray, crate, platform, attach, first, next, add, trap, distance;
};
constexpr Entry games[] = {{0x2cfcb8, 0x2d0538, 0xf0, 0x166c00, 0x14ee90, 0x1b04b0, 0x173e40, 0x257b50, 0x2000e8, 0x24eb68, 0x1efc70,
                            0x25e3b8, 0x2603d0, 0x260668, 0x2591d0, 0x2592b8, 0x1ff278, 0x1ff008, 0x1ff450},
                           {0x3918d0, 0x392154, 0xa0, 0x1aeff0, 0x1a73e0, 0x1fe180, 0x1bf900, 0x3104e8, 0x2e4460, 0x306250, 0x2d3c80,
                            0x315368, 0x316d00, 0x317248, 0x311658, 0x311740, 0x2e3470, 0x2e31c0, 0x2e3618},
                           {0x33b0d0, 0x33b940, 0x90, 0x1dc8b0, 0x1d4ca8, 0x21f740, 0x1eaa80, 0x440848, 0x40cec8, 0x33ca98, 0x3f8448,
                            0x447ca0, 0x449388, 0x4498a0, 0x442b10, 0x442bf8, 0, 0, 0x40bfb0}};

struct Path {
    uint32_t ptr;
    int32_t count() const { return ee_read<int32_t>(ptr); }
    uint32_t word(int i) const { return ee_read<uint32_t>(ptr + 0x1c + 16 * i); }
    void set_word(int i, uint32_t x) const { ee_write(ptr + 0x1c + 16 * i, x); }
};
struct Services;
template <int N> struct Game : moby::ObjectFields {
    using Calls = Services;
    static constexpr Entry e = games[N - 1];
    static constexpr uint32_t kAngles = N == 1 ? 0x40 : 0xf0, kLinks = N == 3 ? 0xd0 : 0xa0;
    static constexpr uint32_t kQuarterTurn = N == 2 ? 0x3fc90fdc : 0x3fc90fdb, kSlots = e.slots;
    static constexpr bool kCarryUnknown2c = N == 1;
    static constexpr moby::Field<uint32_t> vars{N == 1 ? 0x78 : 0x68};
    static constexpr moby::Field<int16_t> kind{N == 1 ? 0xa6 : 0xaa};
    static bool has_slot(int k) { return k == 501 || (N != 1 && k == 512); }
    static uint16_t pose_count(uint32_t m) { return ee_read<uint16_t>(m + (N == 1 ? 0xa8 : 0xac)); }
    static uint32_t at(uint32_t a) { return a; }
    static Path path(int i) { return {ee_read<uint32_t>(e.paths + 4 * i)}; }
};

uint32_t bits(float x) { return std::bit_cast<uint32_t>(x); }
using Quad = std::array<float, 4>;
struct Services {
    Entry e;
    uint32_t seed;
    unsigned count, rays = 0;

    std::vector<uint32_t> events;
    void record(std::initializer_list<uint32_t> args) { events.insert(events.end(), args); }

    void begin_settle(auto m) {
        // A zero-initialized frame, saved registers zero except the interpreter
        // return sentinel.
        ee_write<uint64_t>(kStack + e.frame - 16, -16);
        stack_cursor(m.address());
        if (e.frame == 0x90) record({0x438468, 0x19e1, 0x6c});
    }
    void stack_cursor(uint32_t m) { ee_write(kStack + 0x40, m); }
    uint32_t rand_mod(uint32_t n) {
        record({e.random, n});
        return (seed >> 3) & 1;
    }
    float angle_add(float a, float b) {
        record({e.angle, bits(a), bits(b)});
        return a + b;
    }
    void retire_at(uint32_t a, uint32_t mode) {
        record({e.retire, a, mode});
        ee_write<uint8_t>(a + 0x20, 0xff);
    }
    void retire(auto m) { retire_at(m.address(), e.frame == 0x90); }
    uint32_t hit() const { return ee_read<uint32_t>(e.hit + 0x18); }
    float hit_z() const { return ee_read<float>(e.hit + 0x28); }
    bool ray(uint32_t from, uint32_t to, uint32_t mask, uint32_t ignore, uint32_t last) {
        record({e.ray, from, to, mask, ignore, last});
        const unsigned n = (seed >> (4 * rays++ % 28)) & 7;
        uint32_t target = 0;
        if (n == 2 || n == 3) target = object(4);
        if (n == 4) target = object(5);
        if (n >= 5 && from == kStack && (ee_read<uint32_t>(kStack + 0x40) == object(1) || ee_read<uint8_t>(object(0) + 0x21) == 255))
            target = object(0);
        ee_write(e.hit + 0x18, target);
        ee_write(e.hit + 0x28, float(n) - 3.5f);
        return n != 0;
    }
    bool ray_down(auto m, float dz, bool second) {
        const auto src = m.position(), from = kStack + (second ? 32 : 0);
        auto a = ee_read<Quad>(src), b = a;
        a[2] += dz;
        b[2] = 0.1f;
        ee_write(from, a);
        ee_write(from + 16, b);
        return ray(from, from + 16, 2, 0, 0);
    }
    bool is_crate(uint32_t a, logic::CrateCheck = logic::CrateCheck::Member) {
        record({e.crate, a});
        // Sometimes the upper object ceases to be a crate before linking back.
        const bool invalid =
            a == object(1) && (seed & 0x1000) && ee_read<uint32_t>(data(1) + (e.frame == 0x90 ? 0xd4 : 0xa4)) == object(0);
        return a < object(3) && !invalid;
    }
    bool platform_data(uint32_t a) {
        record({e.platform, a});
        return (seed & 0x100) != 0;
    }
    void attach_at(uint32_t arg, uint32_t target, uint32_t pos, uint32_t ang, uint32_t p, uint32_t q) {
        record({e.attach, arg, target, pos, ang, p, q});
        ee_write(p, ee_read<Quad>(pos));
        ee_write(q, ee_read<Quad>(ang));
    }
    void attach(auto m, uint32_t target, uint32_t p, uint32_t q, bool) {
        attach_at(ee_read<uint32_t>(kStack + 0x44), target, m.position(), m.angles(), p, q);
    }
    uint32_t walk(bool first, uint32_t slot, uint32_t arg, uint32_t x, uint32_t y) {
        record({first ? e.first : e.next, slot, arg, x, y});
        const uint32_t a = first ? object(0) : arg + 0x100;
        const uint32_t result = a < object(count) ? a : 0;
        ee_write(slot, result);
        return result;
    }
    uint32_t first(int i, int g) { return walk(true, kStack + 0x40 + 4 * i, g, 0, 0); }
    uint32_t next(int i, uint32_t m) { return walk(false, kStack + 0x40 + 4 * i, m, 0, 0); }
    void add(uint32_t dst, uint32_t a, uint32_t b) {
        if (e.add) record({e.add, dst, a, b});
        auto v = ee_read<Quad>(a);
        const auto w = ee_read<Quad>(b);
        for (int i = 0; i < 3; ++i) v[i] += w[i];
        ee_write(dst, v);
    }
    void add_up(auto m, auto below) { add(m.position(), m.position(), below.up()); }
    void invalid_link() {
        if (e.trap) record({e.trap});
    }
    void distance(auto a, auto b) { record({e.distance, a.position(), b.position()}); }
};

void install(EeInterpreter& ee, Services& s) {
    const auto e = s.e;
    ee.set_hook(e.random, [&](EeCpu& c) { c.set32(2, s.rand_mod(c.r32(4))); });
    ee.set_hook(e.angle, [&](EeCpu& c) { c.fpr[0] = s.angle_add(c.fpr[12], c.fpr[13]); });
    ee.set_hook(e.retire, [&](EeCpu& c) { s.retire_at(c.r32(4), s.e.frame == 0x90 ? c.r32(5) : 0); });
    ee.set_hook(e.ray, [&](EeCpu& c) { c.set32(2, s.ray(c.r32(4), c.r32(5), c.r32(6), c.r32(7), c.r32(8))); });
    ee.set_hook(e.crate, [&](EeCpu& c) { c.set32(2, s.is_crate(c.r32(4))); });
    ee.set_hook(e.platform, [&](EeCpu& c) { c.set32(2, s.platform_data(c.r32(4))); });
    ee.set_hook(e.attach, [&](EeCpu& c) { s.attach_at(c.r32(4), c.r32(5), c.r32(6), c.r32(7), c.r32(8), c.r32(9)); });
    for (bool first : {true, false})
        ee.set_hook(first ? e.first : e.next, [&, first](EeCpu& c) { s.walk(first, c.r32(4), c.r32(5), c.r32(6), c.r32(7)); });
    if (e.add) ee.set_hook(e.add, [&](EeCpu& c) { s.add(c.r32(4), c.r32(5), c.r32(6)); });
    if (e.trap) ee.set_hook(e.trap, [&](EeCpu&) { s.invalid_link(); });
    ee.set_hook(e.distance, [&](EeCpu& c) { s.record({s.e.distance, c.r32(4), c.r32(5)}); });
    if (e.frame == 0x90) ee.set_hook(0x438468, [&](EeCpu& c) { s.record({0x438468, c.r32(4), c.r32(5)}); });
}

// Observe the next instruction after each conditional branch, including
// branch-likely. The interpreter executes the delay slot in the branch's step.
struct Coverage {
    struct Branch {
        uint32_t target, seen;
    };
    std::map<uint32_t, Branch> branches;
    Branch* previous = nullptr;
    void install(EeInterpreter& ee, Entry e) {
        for (auto pc = e.settle; pc < e.end; pc += 4) {
            uint32_t word = ee_read<uint32_t>(pc), op = word >> 26;
            bool conditional = (op >= 4 && op <= 7) || (op >= 20 && op <= 23) || op == 1 || (word >> 21) == 0x228;
            if ((op == 4 || op == 20) && ((word >> 21) & 31) == ((word >> 16) & 31)) conditional = false;
            if (conditional) branches[pc] = {pc + 4 + 4u * static_cast<int16_t>(word), 0};
            ee.set_probe(pc, [this, pc, conditional, op, word](EeCpu& cpu) {
                if (previous) previous->seen |= previous->target == pc ? 1u : 2u;
                previous = conditional && branches.contains(pc) ? &branches.at(pc) : nullptr;
                // The age resets and division traps use branch-likely with target pc+8.
                // Only the predicate tells whether the delay slot would execute.
                if (previous && (op == 20 || op == 21) && previous->target == pc + 8) {
                    const auto a = (word >> 21) & 31, b = (word >> 16) & 31;
                    const bool equal = cpu.gpr[a].lo == cpu.gpr[b].lo;
                    previous->seen |= (op == 20 ? equal : !equal) ? 1u : 2u;
                    previous = nullptr;
                }
            });
        }
    }
    bool report(const Entry& e) const {
        // With valid group iterators the first cursor has run to zero and the
        // second is the current bottom. Neither the ray nor the attachment writes
        // either cursor.
        const uint32_t exhausted = e.frame == 0xf0 ? 0x2d024c : e.frame == 0xa0 ? 0x391e74 : 0x33b668;
        const uint32_t bottom = e.frame == 0xf0 ? 0x2d0290 : e.frame == 0xa0 ? 0x391eb8 : 0x33b6ac;
        int missing = 0, unreachable = 0;
        for (auto [pc, b] : branches) {
            if (b.seen == 3) continue;
            const bool cursor = (pc == exhausted && b.seen == 1) || (pc == bottom && b.seen == 2);
            const bool divisor = (pc == 0x2cfb70 || pc == 0x2cfbc0 || pc == 0x3917a8 || pc == 0x3917e4) && b.seen == 2;
            const bool impossible = cursor || divisor;
            std::printf("  %08x %s %s\n", pc,
                        b.seen == 1   ? "fallthrough"
                        : b.seen == 2 ? "taken"
                                      : "both",
                        cursor    ? "unreachable by cursor invariant"
                        : divisor ? "unreachable with a nonzero frame rate"
                                  : "missing");
            if (impossible)
                ++unreachable;
            else
                ++missing;
        }
        std::printf("%zu conditional branches, %d unreachable edges, %d missing\n", branches.size(), unreachable, missing);
        return !missing;
    }
};

#include "update_cases.h"

template <class G> void prepare(std::mt19937& rng, unsigned i) {
    auto* ram = ee_get_ram_base();
    std::fill(ram + kArea, ram + kEnd, 0);
    constexpr int kinds[] = {500, 500, 501, 512, 505, 511};
    for (int j = 0; j < 6; ++j) {
        const auto m = object(j), p = data(j), f = p + G::kLinks;
        G::vars.at(m) = j == 5 && rng() % 3 == 0 ? 0u : p;
        G::kind.at(m) = j == 4 ? 999 : j == 5 ? 296 : kinds[rng() % 6];
        G::group.at(m) = i % 3 == 0 ? 255 : (j == 5 && rng() % 2 ? 4 : 3);
        G::slot.at(m) = rng() % 2 ? 255 : 2;
        ee_write(m + 0x10, Quad{float(j), 2, float(i % 100), 1});
        ee_write(m + 0xe0, Quad{0.25f, 0.5f, 1, 0});
        ee_write(m + G::kAngles, Quad{rng() % 4 ? 0.0f : 1.0f, rng() % 4 ? 0.0f : 1.0f, 0.5f, 0});
        ee_write<uint16_t>(m + (G::kAngles == 0x40 ? 0xa8 : 0xac), rng());
        ee_write<uint32_t>(f + 12, rng());
        ee_write<int32_t>(f + 0x20, rng() % 4 ? 0 : -1);
        ee_write<int16_t>(f + 0x26, rng() % 2);
        ee_write<uint32_t>(f + 0x2c, rng());
        ee_write<int32_t>(f + 0x58, rng() % 3);
        if (!j && rng() % 3 == 0) ee_write(f, object(2));
        if (j == 2 && rng() % 2) ee_write(f + 4, object(0));
    }
    ee_write<int32_t>(G::e.slots + 8, 1);
    ee_write(G::e.paths, kPath);
    ee_write<int32_t>(kPath, int(rng() % 7) - 1);
    constexpr uint32_t states[] = {1, 3, 0x111, 0x11, 0x12, 0, 9, 0x110};
    for (int k = 0; k < 6; ++k) ee_write(kPath + 0x1c + k * 16, states[rng() % 8]);
    ee_write(G::e.hit + 0x18, 0u);
    ee_write(G::e.hit + 0x28, 0u);
}

template <class G> bool run(int cases) {
    constexpr auto e = G::e;
    EeInterpreter ee;
    Services services{};
    services.e = e;
    install(ee, services);
    Coverage cov;
    cov.install(ee, e);
    std::mt19937 rng(173);
    std::vector<std::pair<uint32_t, uint32_t>> writes;
    ee.set_write_log(&writes);
    auto* ram = ee_get_ram_base();
    std::vector<uint8_t> initial(kEnd - kArea), expected(initial.size());
    for (int i = 0; i < cases; ++i) {
        prepare<G>(rng, i);
        services = {e, static_cast<uint32_t>(rng()), static_cast<unsigned>(rng() % 5), 0, {}};
        uint32_t entry = object(0);
        if (i == 100) {
            // EE address zero is backed by RAM. Exercise the null guard before +0x36.
            entry = 0;
            G::vars.at(entry) = data(0);
            G::group.at(entry) = 255;
            G::kind.at(entry) = 505;
            services.seed = 0x102;
        }
        auto native = services;
        std::copy(ram + kArea, ram + kEnd, initial.begin());
        ee.cpu() = {};
        ee.cpu().vu0 = &ee.vu0();
        ee.cpu().set32(29, kStack + e.frame);
        writes.clear();
        if (!ee.call(e.settle, {entry}, e.gp, 100000)) {
            std::fprintf(stderr, "EE error %s\n", ee.error().c_str());
            return false;
        }
        for (auto [a, n] : writes)
            if (a < kArea || a + n > kEnd) {
                std::fprintf(stderr, "unexpected EE write %08x\n", a);
                return false;
            }
        std::copy(ram + kArea, ram + kEnd, expected.begin());
        const auto hit = ee_read<Quad>(e.hit + 0x18);
        const auto z = ee_read<uint32_t>(e.hit + 0x28);
        std::copy(initial.begin(), initial.end(), ram + kArea);
        ee_write(e.hit + 0x18, 0u);
        ee_write(e.hit + 0x28, 0u);
        ee_journal_begin();
        logic::Crate<G>::crate_settle(moby::Moby<G>(entry), native);
        std::vector<EeByteRun> runs;
        ee_journal_commit(runs);
        for (const auto& r : runs)
            if ((r.addr < kArea || r.addr + r.after.size() > kEnd) &&
                (r.addr < e.hit + 0x18 || r.addr + r.after.size() > e.hit + 0x2c)) {
                std::fprintf(stderr, "unexpected native write %08x\n", r.addr);
                return false;
            }
        if (std::memcmp(expected.data(), ram + kArea, expected.size()) || services.events != native.events ||
            std::memcmp(&hit, ram + e.hit + 0x18, sizeof hit) || z != ee_read<uint32_t>(e.hit + 0x28)) {
            std::fprintf(stderr, "case %d, events %zu/%zu\n", i, services.events.size(), native.events.size());
            for (size_t j = 0; j < std::min(services.events.size(), native.events.size()); ++j)
                if (services.events[j] != native.events[j]) {
                    std::fprintf(stderr, "arg %zu EE %x native %x\n", j, services.events[j], native.events[j]);
                    break;
                }
            int left = 12;
            for (unsigned j = 0; j < expected.size() && left; ++j)
                if (expected[j] != ram[kArea + j]) {
                    std::fprintf(stderr, "%08x EE %02x native %02x\n", kArea + j, expected[j], ram[kArea + j]);
                    --left;
                }
            return false;
        }
    }
    std::printf("%08x matched %d calls including stack\n", e.settle, cases);
    return cov.report(e);
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    const auto game = std::atoi(argv[1]), cases = argc > 4 ? std::atoi(argv[4]) : 12000;
    const auto base = std::strtoul(argv[3], nullptr, 16);
    std::ifstream input(argv[2], std::ios::binary | std::ios::ate);
    if (game < 1 || game > 3 || !input || base >= 0x2000000 || cases <= 0) return 2;
    const auto size = static_cast<size_t>(input.tellg());
    if (size > 0x2000000 - base || size + base < games[game - 1].end || base > games[game - 1].settle) return 2;
    init_memory();
    ps2fpu::enter_ee_rounding();
    if (!input.seekg(0).read(reinterpret_cast<char*>(ee_get_ram_base() + base), size)) return 2;
    const bool ok = game == 1 ? run<Game<1>>(cases) : game == 2 ? run<Game<2>>(cases) : run<Game<3>>(cases);
    const bool updates_ok = ok && (game == 1   ? update_cases<1>(cases)
                                   : game == 2 ? update_cases<2>(cases)
                                               : update_cases<3>(cases) && update_cases<3, true>(cases));
    shutdown_memory();
    return updates_ok ? 0 : 1;
}
