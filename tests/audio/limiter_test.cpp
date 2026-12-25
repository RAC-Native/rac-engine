// tests/audio: the high-precision mix's limiter (rac/audio/limiter.h): a quiet sound comes out as it went in, a loud one never past the
// threshold, the two channels lowered together, and all the same whatever the size of the device's buffers.
#include <rac/audio/limiter.h>

#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

using rac::audio::AudioLimiter;

namespace {
int g_failed = 0;
#define CHECK(x) ((x) ? void(0) : void((std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x), ++g_failed)))
constexpr int kLate = AudioLimiter::kLook - 1;

std::vector<float> tone(int frames, int channels, float level, float hz) {
    std::vector<float> x(static_cast<std::size_t>(frames * channels));
    for (int i = 0; i < frames; ++i)
        for (int c = 0; c < channels; ++c) x[static_cast<std::size_t>(i * channels + c)] = level * std::sin(6.2831853f * hz * static_cast<float>(i) / 48000.0f) * (c % 2 == 0 ? 1.0f : 0.5f);
    return x;
}
float at(const std::vector<float>& x, int channels, int frame, int c) { return x[static_cast<std::size_t>(frame * channels + c)]; }
}  // namespace

int main() {
    for (const int channels : {1, 2, 6, 8}) {
        const std::vector<float> quiet = tone(9600, channels, 30000.0f, 440.0f);
        std::vector<float> x = quiet;
        AudioLimiter l;
        l.process(x.data(), 9600, channels);
        bool same = true;
        for (int i = 0; i < 9600; ++i)
            for (int c = 0; c < channels; ++c) same &= at(x, channels, i, c) == (i < kLate ? 0.0f : at(quiet, channels, i - kLate, c));
        CHECK(same && l.limited_frames() == 0 && l.over_frames() == 0 && l.peak_in() > 29000.0f);
    }
    // loud: under the threshold, the channels' balance and the wave's shape kept (each frame one gain, which moves smoothly)
    std::mt19937 rng(3);
    for (const float level : {33000.0f, 60000.0f, 400000.0f}) {
        std::vector<float> in = tone(24000, 2, level, 97.0f);
        for (int i = 6000; i < 6010; ++i) in[static_cast<std::size_t>(i * 2)] = 900000.0f;  // (a click over it)
        std::vector<float> x = in;
        AudioLimiter l;
        for (int i = 0; i < 24000;) {
            const int n = std::min(24000 - i, 1 + static_cast<int>(rng() % 700));
            l.process(&x[static_cast<std::size_t>(i * 2)], n, 2);
            i += n;
        }
        std::vector<float> whole = in;
        AudioLimiter once;
        once.process(whole.data(), 24000, 2);
        CHECK(whole == x);
        float loudest = 0.0f, step = 0.0f, last = 0.0f;
        for (int i = kLate; i < 24000; ++i) {
            const float l_in = at(in, 2, i - kLate, 0), r_in = at(in, 2, i - kLate, 1), l_out = at(x, 2, i, 0), r_out = at(x, 2, i, 1);
            loudest = std::max({loudest, std::fabs(l_out), std::fabs(r_out)});
            if (std::fabs(l_in) < 100.0f || std::fabs(r_in) < 100.0f) continue;
            const float g = l_out / l_in;
            CHECK(std::fabs(g - r_out / r_in) < 1e-4f && g > 0.0f && g < 1.0001f);
            if (last != 0.0f) step = std::max(step, std::fabs(g - last));
            last = g;
        }
        CHECK(loudest <= AudioLimiter::kThreshold * 1.0001f && loudest > AudioLimiter::kThreshold * 0.8f);
        CHECK(step < 0.1f && l.limited_frames() > 0 && l.over_frames() > 0);
        // quiet again: untouched again within a second
        std::vector<float> after = tone(96000, 2, 1000.0f, 440.0f);
        const std::vector<float> want = after;
        l.process(after.data(), 96000, 2);
        bool same = true;
        for (int i = 90000; i < 96000; ++i) same &= at(after, 2, i, 0) == at(want, 2, i - kLate, 0);
        CHECK(same);
        // another device: nothing of the old sound in it
        std::vector<float> six(static_cast<std::size_t>(100 * 6), 0.0f);
        l.process(six.data(), 100, 6);
        for (const float v : six) same &= v == 0.0f;
        CHECK(same);
    }
    std::printf("limiter: %s\n", g_failed == 0 ? "ok" : "FAILED");
    return g_failed != 0;
}
