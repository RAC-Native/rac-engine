#include "cases.h"
#include <rac/moby/hit_list.h>
#include <rac/moby/layout.h>

#include <array>
#include <string>

namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return {}; }
uint32_t hw_read32(uint32_t) { return 0; }
void hw_write32(uint32_t, uint32_t) {}
}  // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;

#include <rac/ps2/ps2_fpu.h>

namespace {
constexpr uint32_t source = 0x1800000, list = source + 0x800, centre = list + 0x40, stack = list + 0x400;
struct Sites {
    uint32_t entry, angle, cosine, sine, deliver, size;
};
struct Event {
    uint32_t target;
    std::array<uint32_t, 12> words;
    bool operator==(const Event&) const = default;
};
struct Replies : moby::HitMath {
    uint32_t record;
    std::vector<Event> events;
    float angle(float x, float y, uint32_t) { return x + y; }
    float cosine(float a) { return a * 0.125f; }
    float sine(float a, float) { return a - 0.5f; }
    void deliver(uint32_t target, float) {
        Event e{target, {}};
        std::memcpy(e.words.data(), ee_ram_ptr(record), sizeof(e.words));
        events.push_back(e);
    }
};
struct Extended : Replies {
    uint32_t extra() { return ee_read<uint32_t>(stack); }
};

template <class G, class Calls = Replies>
int compare(EeInterpreter& ee, Fingerprint* hash, Sites s) {
    const auto sp = stack - s.size;
    Calls calls;
    calls.record = sp + 16;
    ee.set_hook(s.angle, [&](EeCpu& c) { c.fpr[0] = calls.angle(c.fpr[12], c.fpr[13], 0); });
    ee.set_hook(s.cosine, [&](EeCpu& c) { c.fpr[0] = calls.cosine(c.fpr[12]); });
    ee.set_hook(s.sine, [&](EeCpu& c) { c.fpr[0] = calls.sine(c.fpr[12], 0); });
    ee.set_hook(s.deliver, [&](EeCpu& c) {
        if (c.r32(5) != calls.record) std::abort();
        calls.deliver(c.r32(4), c.fpr[0]);
    });
    int bad = 0;
    for (unsigned i = 0; i < 4096; ++i) {
        const int n = int(i % 9) - 2;
        auto& cpu = ee.cpu();
        cpu.set32(29, stack);
        const uint32_t flags = i * 0x170003u;
        ee_write(stack, flags ^ 0xac3u);
        ee_write<uint16_t>(source + G::kHitSlot + 2, i * 719);
        for (unsigned j = 0; j < 6; ++j) {
            const auto m = source + 256 * (1 + (j + i) % 4);
            ee_write(list + 4 * j, m);
            ee_write(m + 16, float(i + j) / 8);
            ee_write(m + 20, -float(j));
        }
        ee_write(centre, float(i) * 0.25f);
        ee_write(centre + 4, float(i % 7));
        const moby::ListHit hit{source + (i % 5) * 256, flags, i, i * 31, 5.f, float(i % 29) - 12.f, -1.5f};
        cpu.fpr[12] = hit.damage;
        cpu.fpr[13] = hit.speed;
        cpu.fpr[14] = hit.z;
        std::memset(ee_ram_ptr(sp), 0x57, s.size);
        std::memcpy(ee_ram_ptr(sp), ee_ram_ptr(centre), 16);
        calls.events.clear();
        moby::moby_list_hit_v(moby::Moby<G>(source), ee_read<float>(centre), ee_read<float>(centre + 4),
            [](unsigned j) { return ee_read<uint32_t>(list + 4 * j); }, n, hit, moby::HitRecord{sp + 16}, calls);
        std::array<unsigned char, 64> expected;
        std::memcpy(expected.data(), ee_ram_ptr(sp), expected.size());
        if (hash) {
            for (auto& e : calls.events) hash->add(e.target, e.words);
            hash->add(expected);
            continue;
        }
        const auto events = calls.events;
        calls.events.clear();
        std::memset(ee_ram_ptr(sp), 0x57, s.size);
        if (!ee.call(s.entry, {source, centre, list, uint32_t(n), hit.skip, flags, hit.kind, hit.strength})) return 2;
        if (events != calls.events || std::memcmp(expected.data(), ee_ram_ptr(sp), expected.size())) ++bad;
    }
    if (!hash) std::printf("%06x: %d of 4096 differ\n", s.entry, bad);
    return bad != 0;
}
}  // namespace

int main(int argc, char** argv) {
    init_memory();
    ps2fpu::enter_ee_rounding();
    constexpr uint64_t expected[] = {0x0c3f605d987ade80, 0x0c3f605d987ade80, 0xa543ca4167067e2f};
    return run_cases(argc, argv, expected, [](EeInterpreter& ee, int game, Fingerprint* hash) {
        if (game == 1) return compare<moby::Rac1>(ee, hash, {0x25a9f8, 0x1ff8b0, 0x1ff7e8, 0x1ff800, 0x259a88, 256});
        if (game == 2) return compare<moby::Rac2>(ee, hash, {0x312d78, 0x2e3b10, 0x2e3a48, 0x2e3a60, 0x3121e0, 192});
        return compare<moby::Rac3, Extended>(ee, hash, {0x4445e0, 0x40c490, 0x40c3c8, 0x40c3e0, 0x443840, 272});
    });
}
