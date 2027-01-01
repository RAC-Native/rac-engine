#include "cases.h"
#include <rac/moby/update.h>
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
constexpr uint32_t base = 0x1800000, stack = base + 0x5000, fn = base + 0x8000;
struct Sites {
    uint32_t gp, queue, setup, visible, animate, place, camera, output, swap, selector, saved;
};
struct View {
    bool visible(uint32_t m, unsigned d, unsigned draw) {
        return draw || d == 255 || ee_read<float>(m + 0x10) <= d;
    }
};
template <class G> struct Calls : moby::UpdateList<G> {
    std::vector<uint32_t> events;
    void animate(uint32_t m) {
        events.push_back(m);
        if (m & 0x100) ee_write<uint32_t>(m + G::kUpdate, fn);
    }
    void update(uint32_t, uint32_t m) {
        events.push_back(m + 1);
        ee_write<uint16_t>(m + 0x34, ee_read<uint16_t>(m + 0x34) ^ 4);
        ee_write<uint8_t>(m + 0x120, 0xfd);
    }
    void place(uint32_t m) { events.push_back(m + 2); }
};

template <class G> int compare(EeInterpreter& ee, Fingerprint* hash, Sites s) {
    constexpr uint32_t pool = G::kMobysPtr, head = pool + 12, list = base + 0x2000;
    uint32_t seed = 8723;
    auto word = [&] { return seed = seed * 1664525u + 1013904223; };
    Calls<G> calls;
    View view;
    uint32_t first = 0;
    ee.set_hook(s.animate, [&](EeCpu& c) { calls.animate(c.r32(4)); });
    ee.set_hook(fn, [&](EeCpu& c) { calls.update(fn, c.r32(4)); });
    ee.set_hook(s.place, [&](EeCpu& c) { calls.place(c.r32(4)); });
    std::memset(ee_ram_ptr(s.camera), 0, 64);
    for (auto pc : {s.swap, s.queue, s.setup, s.visible}) {
        if (!pc) continue;
        if (pc == s.visible) ee.set_hook(s.queue, [&](EeCpu& c) { c.set32(2, first); });
        for (unsigned i = 0; i < 2048; ++i) {
            const unsigned n = i % 21;
            const uint32_t arg = pc == s.swap ? (i & 3) : head + 4;
            const auto prepare = [&] {
                std::memset(ee_get_scratchpad_base(), 0xab, 0x4000);
                std::memset(ee_ram_ptr(base), 0, 0x2200);
                std::memset(ee_ram_ptr(s.output), 0xab, 128);
                for (unsigned j = 0; j < 5; ++j) ee_write(pool + j * 4, word());
                ee_write(pool, base);
                if (s.swap) {
                    ee_write(s.selector, i >> 2 & 1);
                    for (unsigned j = 0; j < 4; ++j) ee_write(s.saved + 4 * j, word());
                }
                ee_write(G::kLastGroup, 1u);
                ee_write(G::kGroups, list);
                first = n ? base : 0;
                for (unsigned j = 0; j < n; ++j) {
                    const auto m = base + j * 256;
                    const auto bits = word();
                    ee_write<uint8_t>(m + 0x20, bits & 8 ? 0 : 0xfe);
                    ee_write<uint8_t>(m + 0x21, j % 2 ? 0xff : 0);
                    ee_write<uint8_t>(m + 0x22, (bits >> 16) % 4);
                    ee_write(m + 0x28, j + 1 == n ? 0 : m + 256);
                    ee_write(m + 0x10, float(bits >> 24));
                    ee_write<uint8_t>(m + 0x30, i % 7 ? 100 : 255);
                    ee_write<uint8_t>(m + 0x31, bits & 1);
                    ee_write<uint16_t>(m + 0x34, bits >> 4);
                    ee_write<uint8_t>(m + 0x7e, bits >> 12);
                    ee_write(m + G::kUpdate, bits & 0x8000 ? fn : 0u);
                    if (!(j % 2)) ee_write<uint16_t>(list + j, j | (j + 2 >= n ? 0x8000 : 0));
                }
                ee_write<uint8_t>(base + n * 256 + 0x20, 0xff);
                ee_write(base + n * 256 + 0x28, 73u);
                calls.events.clear();
            };
            auto memory = [&] {
                std::vector<uint8_t> v;
                auto add = [&](uint32_t a, int size) {
                    auto p = static_cast<uint8_t*>(ee_ram_ptr(a));
                    v.insert(v.end(), p, p + size);
                };
                add(base, 0x2200);
                add(pool, 20);
                add(s.output, 128);
                add(0x70000000, 0x4000);
                if (s.swap) {
                    add(s.selector, 4);
                    add(s.saved, 16);
                }
                return v;
            };
            const auto initial = seed;
            prepare();
            if (pc == s.swap) moby::moby_lists_swap(arg, s.selector, s.saved, pool);
            if (pc == s.queue) {
                auto q = moby::moby_visible_queue<Calls<G>>({base, G::kGroups, 1, s.output}, view);
                first = q.first;
                if constexpr (G::kResetLinks) ee_write(arg, q.last);
            }
            if (pc == s.setup) moby::moby_update_pass(base, s.output, head, calls);
            if (pc == s.visible) moby::moby_update_visible(head, first, calls);
            const auto result = memory();
            if (hash) {
                hash->add(first);
                hash->bytes(result.data(), result.size());
                for (auto e : calls.events) hash->add(e);
                continue;
            }
            auto events = calls.events;
            const auto answer = first;
            seed = initial;
            prepare();
            ee.cpu().set32(29, stack);
            if (!ee.call(pc, {arg}, s.gp)) return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
            auto actual = memory();
            if (events != calls.events || result != actual || (pc == s.queue && answer != ee.cpu().r32(2)))
                return std::fprintf(stderr, "%x case %u offset %zx events %zu/%zu\n", pc, i,
                    std::mismatch(result.begin(), result.end(), actual.begin()).first - result.begin(), events.size(), calls.events.size()), 1;
        }
        if (!hash) std::printf("%06x 2048 matched\n", pc);
    }
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    init_memory();
    constexpr uint64_t expected[] = {0xb610d168cb165712, 0x0717373d90ec9bec, 0x94bd6927b2a513f9};
    return run_cases(argc, argv, expected, [](EeInterpreter& ee, int game, Fingerprint* hash) {
        if (game == 1) return compare<moby::Rac1>(ee, hash, {0x166c00, 0x250768, 0x264740, 0x264848, 0x250480, 0x250df8,
                                                            0x166dc0, 0x1aba00, 0x235668, 0x15f728, 0x15fa70});
        if (game == 2) return compare<moby::Rac2>(ee, hash, {0x1aeff0, 0x308290, 0x322720, 0x322828, 0x307f98, 0x308938,
                                                            0x1b94c0, 0x1fb3e0, 0x2ec088, 0x1a90d4, 0x1b22d8});
        return compare<moby::Rac3>(ee, hash, {0x1dc8b0, 0x438f28, 0x45b1a8, 0x45b2b8, 0x4389d8, 0x439610,
                                             0x1df900, 0x21e8e0, 0, 0, 0});
    });
}
