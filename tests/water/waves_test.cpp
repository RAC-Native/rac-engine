// tests/water/waves_test.cpp: rac::water (docs/water.md): the waves spread at their speed, round, die down, never come back from
// the edge and never blow up; the grid follows the view without moving them; a body makes waves only while it moves through the water.
#include <rac/water/waves.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <algorithm>

using namespace rac::water;

namespace {
int g_failed = 0, g_checks = 0;
void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) ++g_failed, std::printf("FAILED: %s\n", what);
}
float highest(const Waves& w) {
    float m = 0;
    for (int i = 0; i < w.size() * w.size(); ++i) m = std::max(m, std::fabs(w.heights()[i]));
    return m;
}
double sum(const Waves& w) {
    double s = 0;
    for (int i = 0; i < w.size() * w.size(); ++i) s += static_cast<double>(w.heights()[i]);
    return s;
}
void steps(Waves& w, int n) {
    for (int i = 0; i < n; ++i) w.step();
}
// how far from the middle the ring's front stands in a direction: the outermost place over a share of the highest wave
float front(const Waves& w, float dx, float dy) {
    const float floor = 0.35f * highest(w);
    for (float r = 15.0f; r > 0.0f; r -= 0.02f)
        if (std::fabs(w.at(dx * r, dy * r)) > floor) return r;
    return 0.0f;
}

void spreading() {
    WaveParams p;
    p.half_life = 100.0f;  // (the speed alone)
    Waves w(p);
    check(w.quiet() && w.box(1.0f)[3] == 0.0f, "flat at first, and off for the shader");
    w.drop(0, 0, 0.8f, 0.2f);
    check(!w.quiet() && w.box(0.5f)[3] == 0.5f && w.box(0.5f)[2] == 8.0f, "a drop: on");
    check(std::fabs(sum(w)) < 0.02 * 0.2 * 3.14 * 0.8 * 0.8 / (0.125 * 0.125), "a drop adds no water");
    steps(w, 60);
    const float a = front(w, 1, 0);
    steps(w, 60);
    const float b = front(w, 1, 0);
    check(std::fabs((b - a) - p.speed) < 0.25f, "a ring spreads at the speed asked for");
    const float s = std::sqrt(0.5f), c = front(w, s, s), d = front(w, 0, -1);
    check(std::fabs(c - b) < 0.2f && std::fabs(d - b) < 0.05f, "round: as far along the axes as between them");
    check(std::fabs(w.at(1.0f, 0.5f) - w.at(-1.0f, 0.5f)) < 1e-6f && std::fabs(w.at(0.5f, 1.0f) - w.at(1.0f, 0.5f)) < 1e-6f, "the same on every side");
}

void dying() {
    Waves w;
    w.drop(0, 0, 0.8f, 0.2f);
    steps(w, 30);
    const float a = highest(w);
    steps(w, 60);
    check(highest(w) < 0.6f * a, "a ring dies down");
    int n = 90;
    while (!w.quiet() && n < 1200) w.step(), ++n;
    check(w.quiet() && highest(w) == 0.0f, "and is gone, to the last bit");
    check(n > 120, "but not at once");
    // (the height alone, a long wave: half in half_life. A standing wave as wide as the grid lets spreading take nothing)
    WaveParams p;
    p.border = 1;
    Waves v(p);
    v.drop(0, 0, 14.0f, 0.2f);
    double e0 = 0, e1 = 0;
    const auto energy = [&](const Waves& q) {
        double e = 0;
        for (int i = 0; i < q.size() * q.size(); ++i) e += static_cast<double>(q.heights()[i]) * static_cast<double>(q.heights()[i]);
        return e;
    };
    // (from crest to crest: the largest over a while)
    for (int i = 0; i < 54; ++i) v.step(), e0 = std::max(e0, energy(v));
    for (int i = 0; i < 54; ++i) v.step();
    for (int i = 0; i < 54; ++i) v.step(), e1 = std::max(e1, energy(v));
    const double left = std::sqrt(e1 / e0);  // (two half lives later)
    check(left > 0.1 && left < 0.45, "the damping is about the half life asked for");
}

void edge() {
    // The same drop on a grid twice as wide, which its waves do not leave in that time: what differs is what the border sent back
    WaveParams p, wide;
    p.half_life = wide.half_life = 100.0f;
    p.size = 128;
    wide.size = 512;
    Waves a(p), b(wide);
    a.drop(0, 0, 0.8f, 0.2f);
    b.drop(0, 0, 0.8f, 0.2f);
    steps(a, 40);
    const float ring = highest(a);
    steps(b, 40);
    float back = 0;
    for (int t = 0; t < 200; ++t) {
        a.step(), b.step();
        for (float x = -4; x <= 4; x += 0.5f) back = std::max(back, std::fabs(a.at(x, 1.0f) - b.at(x, 1.0f)));
    }
    check(back < 0.05f * ring, "no wave comes back from the edge");
}

void stable() {
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> at(-20, 20), r(0.01f, 6), h(-3, 3);
    WaveParams p;
    p.speed = 60.0f;  // (more than the grid can carry: held to what it can)
    Waves w(p);
    for (int t = 0; t < 600; ++t) {
        for (int k = 0; k < 6; ++k) w.drop(at(rng), at(rng), r(rng), h(rng));
        w.centre(at(rng) * 0.05f, at(rng) * 0.05f);
        w.step();
    }
    const float top = highest(w);
    check(std::isfinite(top) && top <= p.max_height, "whatever falls in, no wave past the highest allowed");
    const float nan = std::numeric_limits<float>::quiet_NaN();
    w.drop(nan, 0, 1, 1), w.drop(0, 0, 1, nan), w.centre(nan, 0), w.step();
    check(std::isfinite(highest(w)), "a broken number is left out");
}

void scrolling() {
    Waves a, b;
    a.centre(100.03f, -40.0f), b.centre(100.03f, -40.0f);
    a.drop(100, -40, 0.8f, 0.2f), b.drop(100, -40, 0.8f, 0.2f);
    for (int t = 0; t < 60; ++t) {
        a.step(), b.step();
        b.centre(100.03f + 0.03f * static_cast<float>(t), -40.0f - 0.05f * static_cast<float>(t));
    }
    float off = 0;
    for (float x = 96; x < 104; x += 0.125f)
        for (float y = -44; y < -36; y += 0.125f) off = std::max(off, std::fabs(a.at(x, y) - b.at(x, y)));
    check(off < 1e-6f, "the waves stay in their place as the grid moves");
    b.centre(500, 500);
    check(b.quiet(), "and are left behind by a jump");
    b.drop(0, 0, 1, 1);
    check(b.quiet(), "a drop off the grid does nothing");
    // (a scroll must not leave what it moved out of in the rim)
    a.centre(100.03f + 10.0f, -40.0f);
    a.step();
    float rim = 0;
    for (int i = 0; i < a.size(); ++i) rim = std::max(rim, std::fabs(a.heights()[i]) + std::fabs(a.heights()[i * a.size()]));
    check(rim == 0.0f, "the rim is flat");
}

void foam() {
    Waves w;
    const auto most = [&] { return *std::max_element(w.foam(), w.foam() + w.size() * w.size()); };
    w.drop(0, 0, 1.0f, 0.03f), steps(w, 30);
    check(most() == 0.0f, "a low ring: no foam");
    w.reset();
    float before = 0, jump = 0;
    for (int t = 0; t < 20; ++t) {
        w.drop(0.02f * static_cast<float>(t), 0, 0.8f, -0.12f), w.step();
        jump = std::max(jump, most() - before), before = most();
    }
    check(before > 0.1f && before <= 1.0f && jump <= 0.081f, "steep crests foam, little by little");
    std::vector<float> tx;
    w.texels(tx);
    check(tx.size() == static_cast<size_t>(2 * w.size() * w.size()) && tx[2 * 33000] == w.heights()[33000] && tx[2 * 33000 + 1] == w.foam()[33000],
          "side by side for the shader");
    const float high = highest(w);
    steps(w, 60);
    check(most() > 0.2f * before && highest(w) < high, "it stays after the wave");
    w.centre(3, 0);
    check(most() > 0.2f * before, "and in its place as the grid moves");
    steps(w, 1200);
    check(w.quiet() && most() == 0.0f, "then goes");
}

// orig: (none) — the formula written plainly, one number at a time: what step() must give to the last bit
void plain() {
    Waves w;
    const WaveParams& p = w.params();
    const int n = w.size();
    const size_t cells = static_cast<size_t>(n) * static_cast<size_t>(n);
    for (int t = 0; t < 40; ++t) {
        const float s = 0.05f * static_cast<float>(t);
        w.drop(-9.0f + 3 * s, 4 * std::sin(s), 0.9f, 0.3f - 0.02f * static_cast<float>(t)), w.step();
    }
    const auto grid = [cells](const float* g) { return std::vector<float>(g, g + cells); };
    std::vector<float> last = grid(w.heights());
    w.step();
    const float c = p.speed * p.tick / p.cell, k = c * c, side = k * (4.0f / 6.0f), diag = k * (1.0f / 6.0f);
    const float open = std::exp(-2.0f * std::log(2.0f) * p.tick / p.half_life), fade = std::exp(-std::log(2.0f) * p.tick / p.foam_half_life);
    const float per = 0.5f / p.cell, low = 0.4f * 0.4f, over = 1.0f / (3.0f * 0.4f * 0.4f);
    const auto keep = [&](int i) {
        const float in = std::max(0.0f, static_cast<float>(p.border - std::min(i, n - 1 - i)) / static_cast<float>(p.border));
        return open * (1.0f - 0.35f * in * in * in);
    };
    int wrong = 0;
    for (int t = 0; t < 120; ++t) {
        const std::vector<float> h = grid(w.heights()), f = grid(w.foam());
        w.step();
        const float *H = w.heights(), *F = w.foam();
        for (int j = 1; j < n - 1; ++j)
            for (int i = 1; i < n - 1; ++i) {
                const float* m = h.data() + j * n + i;
                const float s = m[-1] + m[1] + m[-n] + m[n], x = m[-n - 1] + m[-n + 1] + m[n - 1] + m[n + 1];
                const float lap = side * s + diag * x - (4.0f * side + 4.0f * diag) * m[0];
                float v = m[0] + (m[0] - last[static_cast<size_t>(j * n + i)]) * std::min(keep(i), keep(j)) + lap;
                v = std::min(std::max(v, -p.max_height), p.max_height);
                wrong += (std::fabs(v) < 1e-9f ? 0.0f : v) != H[j * n + i];
                const float *a = H + j * n + i, *q = f.data() + j * n + i;
                const float sx = (a[1] - a[-1]) * per, sy = (a[n] - a[-n]) * per;
                const float steep = std::min(std::max((sx * sx + sy * sy - low) * over, 0.0f), 1.0f), crest = std::min(std::max(a[0] * 12.0f, 0.0f), 1.0f);
                const float old = (0.96f * q[0] + 0.01f * (q[-1] + q[1] + q[-n] + q[n])) * fade, g = old + (1.0f - old) * steep * crest * 0.08f;
                wrong += (g < 1e-3f ? 0.0f : g) != F[j * n + i];
            }
        last = h;
    }
    check(wrong == 0, "four at a time gives the plain formula's bits");
}

// orig: (none) — foam carried to the grid's edge by a view that moves does not stay there
void foam_edge() {
    Waves w;
    for (int t = 0; t < 40; ++t) w.drop(0.05f * static_cast<float>(t), 0, 0.8f, -0.2f), w.step();
    const float half = 0.5f * static_cast<float>(w.size()) * w.cell();
    w.centre(half + 1.0f, 0);
    const float* f = w.foam();
    float rim = 0;
    for (int i = 0; i < w.size(); ++i) rim = std::max(rim, f[i * w.size()]);
    steps(w, 1200);
    check(rim == 0.0f && w.quiet(), "foam at the edge goes too, and the grid rests");
}

void surface() {
    Surface s;
    float z = -1;
    check(!s.level(0, 0, 0, 100, &z), "no water");
    const float a[] = {0, 0, 5}, b[] = {10, 0, 5}, c[] = {0, 10, 6}, d[] = {0, 0, 9}, e[] = {10, 0, 9}, f[] = {0, 10, 9}, up[] = {0, 0.5f, 50};
    s.triangle(a, b, c), s.triangle(d, f, e), s.triangle(a, b, up), s.triangle(a, a, b);
    check(s.size() == 2, "a waterfall and an empty triangle are no surface");
    check(s.level(2, 5, 5, 2, &z) && std::fabs(z - 5.5f) < 1e-5f, "the height on a slope");
    check(s.level(2, 5, 8, 9, &z) && z == 9.0f, "of two, the nearest");
    check(!s.level(2, 5, 20, 3, &z) && !s.level(8, 8, 5, 9, &z), "too far, and past the edge");
}

void bodies() {
    check(std::fabs(cut_radius({0, 0, 1, 3, 0.5f}, 2) - 0.5f) < 1e-6f, "standing in it: the whole radius");
    check(std::fabs(cut_radius({0, 0, 1, 1, 0.5f}, 0.7f) - 0.4f) < 1e-6f && cut_radius({0, 0, 1, 1, 0.5f}, 0) == 0.0f, "a ball's cut, and none");
    Waves w;
    Bodies all;
    Body b{0, 0, 0, 1, 0.5f};
    const auto tick = [&](const Body& q, float level) { all.begin(), all.move(w, 1, q, level), all.end(), w.step(); };
    for (int t = 0; t < 30; ++t) tick(b, 0.5f);
    check(w.quiet(), "standing still: nothing");
    for (int t = 0; t < 60; ++t) b.x += 0.05f, tick(b, 0.5f);
    const float wake = highest(w);
    check(wake > 0.02f && wake < 0.4f, "walking: a wake");
    check(std::fabs(w.at(1.0f, 0)) > 2e-3f, "behind it too");
    for (int t = 0; t < 1200 && !w.quiet(); ++t) tick(b, 0.5f);
    check(w.quiet(), "stopped: it dies down");
    b.x = 9.0f, tick(b, 0.5f);
    check(w.quiet(), "put somewhere else: nothing");
    Body ball{0, 0, 3, 3, 0.4f};
    for (int t = 0; t < 40; ++t) ball.z0 = ball.z1 = 3.0f - 0.04f * static_cast<float>(t), tick(ball, 0.0f);
    check(w.quiet(), "falling through the air: nothing");
    for (int t = 0; t < 40; ++t) ball.z0 = ball.z1 = ball.z0 - 0.04f, tick(ball, 0.0f);
    check(!w.quiet() && highest(w) > 0.01f, "into the water: a ring");
    w.reset();
    Body shot{0, 0, 1, 1, 0.1f};
    tick(shot, 0.0f);
    shot.x = 1, shot.z0 = shot.z1 = -1;
    tick(shot, 0.0f);
    check(std::fabs(w.at(0.5f, 0)) > 1e-3f && w.at(1.5f, 0) == 0.0f, "a shot through the surface between two ticks: a ring where it went in");
    w.reset();
    all.clear();
    Body diver{0, 0, 2, 3, 0.4f};
    tick(diver, 0.0f);
    for (int t = 0; t < 9; ++t) all.begin(), all.end(), w.step();
    check(w.quiet() && all.size() == 1, "not seen for some ticks: kept");
    diver.z0 = -0.5f, diver.z1 = 0.5f;
    tick(diver, 0.0f);
    check(highest(w) > 0.05f, "seen again in the water: its splash");
    w.reset();
    all.clear();
    tick({0, 0, 1, 2, 0.4f}, 0.0f), tick({0, 0, 0.3f, 1.3f, 0.4f}, 0.0f);
    const float fast = highest(w);
    w.reset();
    all.clear();
    tick({0, 0, 0.45f, 1.45f, 0.4f}, 0.0f), tick({0, 0, 0.3f, 1.3f, 0.4f}, 0.0f);
    check(fast > 1.2f * highest(w), "the faster it falls in, the higher the splash");
    for (uint32_t t = 0; t <= Bodies::kAway; ++t) all.begin(), all.end();
    check(all.size() == 0, "what is gone is forgotten");
    w.reset();
    all.begin(), all.move(w, 2, {0, 0, 0, 0, 1}, 0), all.dry(3, {0, 0, 0, 0, 1}), all.end();
    check(w.quiet() && all.size() == 2, "what appears in the water makes nothing");
}

void timing() {
    Waves w;
    w.drop(0, 0, 2, 0.5f);
    const auto t0 = std::chrono::steady_clock::now();
    constexpr int kN = 200;
    for (int t = 0; t < kN; ++t) {
        if (t % 20 == 0) w.drop(static_cast<float>(t % 7), 0, 1, 0.3f);
        w.step();
    }
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / kN;
    std::printf("a step of %d x %d: %.0f us\n", w.size(), w.size(), us);
}
}  // namespace

int main() {
    spreading(), dying(), edge(), stable(), scrolling(), foam(), plain(), foam_edge(), surface(), bodies(), timing();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
