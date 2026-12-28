// tests/core/respawn_test.cpp: made up walks. The trail holds the last places the hero stood on long enough, a spacing apart, and gives the
// nearest one that is good now, asking about as few as it can.
#include <rac/core/respawn.h>

#include <algorithm>
#include <cstdio>
#include <random>
#include <vector>

namespace {
int fails = 0;
#define CHECK(x) ((x) ? void() : (++fails, void(std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x))))

struct Pose {
    float x = 0, y = 0;
    int id = 0;
};
float far2(const Pose& a, const Pose& b) { return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y); }

template <std::size_t Capacity> void walk(unsigned seed) {
    std::mt19937 r(seed);
    const auto upto = [&](unsigned n) { return static_cast<int>(r() % n); };
    const uint32_t settle = static_cast<uint32_t>(upto(5));
    const float spacing = static_cast<float>(upto(4));
    rac::RespawnTrail<Pose, Capacity> trail;
    std::vector<Pose> want;  // the newest first
    uint32_t safe_for = 0;
    Pose p;
    for (int tick = 0; tick < 400; ++tick) {
        p.x += static_cast<float>(upto(3) - 1), p.y += static_cast<float>(upto(3) - 1), p.id = tick;
        const bool safe = upto(6) != 0;
        trail.sample(safe, p, settle, spacing, far2);
        safe_for = safe ? safe_for + 1 : 0;
        if (safe && safe_for >= settle && (want.empty() || far2(want[0], p) >= spacing * spacing)) {
            want.insert(want.begin(), p);
            if (want.size() > Capacity) want.pop_back();
        }
        CHECK(trail.count == want.size());
        for (std::size_t i = 0; i < want.size() && i < trail.count; ++i) CHECK(trail.ground[i].id == want[i].id);

        // the nearest good place, the newest of two as near; the ones asked about: nearest first, none after it, none twice
        const Pose target{static_cast<float>(upto(21) - 10), static_cast<float>(upto(21) - 10)};
        const unsigned good = r();
        const auto ok = [&](const Pose& q) { return (good >> (q.id % 32) & 1) != 0; };
        std::vector<Pose> near = want;
        std::stable_sort(near.begin(), near.end(), [&](const Pose& a, const Pose& b) { return far2(target, a) < far2(target, b); });
        std::vector<int> asked, ask;
        const auto got = trail.nearest(target, far2, [&](const Pose& q) { return asked.push_back(q.id), ok(q); });
        const Pose* first = nullptr;
        for (const Pose& q : near) {
            ask.push_back(q.id);
            if (ok(q)) {
                first = &q;
                break;
            }
        }
        CHECK(got.has_value() == (first != nullptr) && (first == nullptr || got->id == first->id));
        CHECK(asked == ask);
    }
}
}  // namespace

int main() {
    for (unsigned seed = 0; seed < 300; ++seed) walk<1>(seed), walk<3>(seed), walk<12>(seed);
    std::printf("respawn: %s\n", fails == 0 ? "ok" : "failed");
    return fails != 0;
}
