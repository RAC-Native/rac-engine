// What Reactive Water costs the processor, without a game: a swimmer, others and shots on a sea, a tick at a time, each part timed.
// Built as the games build the engine (CMakeLists.txt). Only the module's public functions, so it also times an older waves.cpp:
// tests/water/bench.sh <commit>
#include <rac/water/waves.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

using namespace rac::water;
using Clock = std::chrono::steady_clock;

namespace {
constexpr int kWarm = 180;
enum Part { kCentre, kBodies, kStep, kTexels, kCopy, kParts };

struct Case { const char* name; int bodies, side; bool shots; };  // (side: the sea is 2 side side triangles)

double us(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::micro>(b - a).count(); }

void run(const Case& c, int ticks, bool paced) {
    Waves w;
    Bodies bodies;
    Surface sea;
    const float cell = 64.0f / static_cast<float>(c.side);
    for (int j = 0; j < c.side; ++j)
        for (int i = 0; i < c.side; ++i) {
            const float x = -32 + static_cast<float>(i) * cell, y = -32 + static_cast<float>(j) * cell;
            const float p[4][3] = {{x, y, 0}, {x + cell, y, 0}, {x, y + cell, 0}, {x + cell, y + cell, 0}};
            sea.triangle(p[0], p[1], p[2]), sea.triangle(p[1], p[3], p[2]);
        }
    std::vector<float> texels;
    std::vector<char> staging(static_cast<size_t>(w.size()) * static_cast<size_t>(w.size()) * 8);
    std::vector<char> rest(paced ? 48u << 20 : 0);  // (the rest of a frame's work, which takes the caches)
    std::vector<double> whole;
    double part[kParts] = {};
    auto next = Clock::now();
    for (int t = 0; t < ticks + kWarm; ++t) {
        if (paced) {
            for (size_t i = 0; i < rest.size(); i += 64) ++rest[i];
            next += std::chrono::microseconds(16667);
            std::this_thread::sleep_until(next);
        }
        const float s = static_cast<float>(t) / 60.0f, x = 12 * std::cos(0.4f * s), y = 12 * std::sin(0.4f * s);
        Clock::time_point at[kParts + 1];
        at[0] = Clock::now();
        w.centre(x, y);
        at[1] = Clock::now();
        bodies.begin();
        for (int k = 0; k < c.bodies; ++k) {
            const float f = static_cast<float>(k), a = f + 0.3f * s;
            Body b;
            b.x = x + 1.1f * f * std::cos(a), b.y = y + 1.1f * f * std::sin(a), b.radius = 0.45f;
            b.z0 = -0.4f + 0.15f * std::sin(6 * s + f), b.z1 = b.z0 + 0.6f;
            float level = 0;
            if (sea.level(b.x, b.y, 0.0f, 4.0f, &level)) bodies.move(w, static_cast<uint64_t>(k) + 1, b, level);
        }
        bodies.end();
        if (c.shots && t % 20 == 0) w.drop(x + 5 * std::sin(s), y + 5 * std::cos(s), 1.5f, -0.35f);
        at[2] = Clock::now();
        w.step();
        at[3] = Clock::now();
        if (!w.quiet()) w.texels(texels);
        at[4] = Clock::now();
        if (!w.quiet()) std::memcpy(staging.data(), texels.data(), staging.size());
        __asm__ volatile("" : : "r"(staging.data()) : "memory");
        at[5] = Clock::now();
        if (t < kWarm) continue;
        for (int k = 0; k < kParts; ++k) part[k] += us(at[k], at[k + 1]);
        whole.push_back(us(at[0], at[kParts]));
    }
    std::sort(whole.begin(), whole.end());
    double sum = 0;
    for (double v : whole) sum += v;
    const double n = static_cast<double>(whole.size());
    std::printf("%-28s %6.0f %6.0f %6.0f %6.0f %6.0f | %6.0f %6.0f %6.0f\n", c.name, part[kCentre] / n, part[kBodies] / n, part[kStep] / n,
                part[kTexels] / n, part[kCopy] / n, sum / n, whole[whole.size() / 2], whole[whole.size() * 99 / 100]);
}
}  // namespace

int main(int argc, char** argv) {
    int ticks = 1200;
    bool paced = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "paced") paced = true;
        else ticks = std::max(std::atoi(argv[i]), 60);
    }
    if (paced) ticks = std::min(ticks, 600);
    std::printf("microseconds a tick, %d ticks%s\n%-28s %6s %6s %6s %6s %6s | %6s %6s %6s\n", ticks, paced ? ", 60 a second with cold caches" : "",
                "", "centre", "bodies", "step", "texels", "copy", "all", "median", "99%");
    for (const Case& c : {Case{"nothing in the water", 0, 16, false}, Case{"one swimmer", 1, 16, false}, Case{"12 bodies, shots", 12, 16, true},
                          Case{"30 bodies, 4096 triangles", 30, 45, true}})
        run(c, ticks, paced);
    return 0;
}
