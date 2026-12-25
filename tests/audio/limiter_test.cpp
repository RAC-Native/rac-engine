// tests/audio: the high-precision mix's limiter (rac/audio/limiter.h): a quiet sound comes out as it went in, a loud one never past the
// threshold, the two channels lowered together, and all the same whatever the size of the device's buffers; bit by bit what going through
// the whole window at every frame gives, in the games' float mode too.
#include <rac/audio/limiter.h>

#include <cfenv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#if defined(__SSE2__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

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
// The limiter as its text says it: the window's least and the box's sum worked out anew at every frame
struct Plain {
    static constexpr int kLook = AudioLimiter::kLook;
    int channels, pos = 0;
    float held = 1.0f;
    std::vector<float> need = std::vector<float>(kLook, 1.0f), box = need, delay = std::vector<float>(static_cast<std::size_t>(kLook * channels), 0.0f);
    std::uint64_t limited = 0;
    void process(std::vector<float>& x) {
        for (std::size_t i = 0; i < x.size(); i += static_cast<std::size_t>(channels)) {
            float peak = 0.0f, least = 1.0f, sum = 0.0f;
            for (int c = 0; c < channels; ++c) peak = std::max(peak, std::fabs(x[i + static_cast<std::size_t>(c)]));
            need[static_cast<std::size_t>(pos)] = peak > AudioLimiter::kThreshold ? AudioLimiter::kThreshold / peak : 1.0f;
            for (const float n : need) least = std::min(least, n);
            const float next = held + (least - held) * (1.0f / (0.080f * 48000.0f));
            held = least < held || least - held < 2e-4f || next == held ? least : next;
            box[static_cast<std::size_t>(pos)] = held;
            for (const float b : box) sum += b;
            const float g = std::min(sum / static_cast<float>(kLook), 1.0f);
            limited += g < 1.0f;
            for (int c = 0; c < channels; ++c) {
                delay[static_cast<std::size_t>(pos * channels + c)] = x[i + static_cast<std::size_t>(c)];
                x[i + static_cast<std::size_t>(c)] = delay[static_cast<std::size_t>((pos + 1) % kLook * channels + c)] * g;
            }
            pos = (pos + 1) % kLook;
        }
    }
};
// quiet and loud by turns, clicks, silence, steps that hold the least for longer than the window, the last floats before 0
void same_as_plain(const char* mode) {
    std::mt19937 rng(11);
    const auto part = [&](float most) { return static_cast<float>(static_cast<int>(rng() % 200001) - 100000) * (most / 100000.0f); };
    for (const int channels : {1, 2, 6, 8}) {
        std::vector<float> x;
        for (int piece = 0; piece < 400; ++piece) {
            const int kind = static_cast<int>(rng() % 7), n = 1 + static_cast<int>(rng() % 300);
            const float level = 20000.0f + static_cast<float>(rng() % 100000);
            for (int i = 0; i < n * channels; ++i)
                x.push_back(kind == 0 ? 0.0f : kind == 1 ? level : kind == 2 ? part(level) : kind == 3 ? part(1e-38f) : kind == 4 && i == 0 ? 1e30f : part(30000.0f));
        }
        x.resize(x.size() + static_cast<std::size_t>(48000 * channels), 5.0f);  // (and a second for the gain to come back)
        std::vector<float> want = x;
        Plain plain{channels};
        plain.process(want);
        AudioLimiter l;
        l.process(x.data(), static_cast<int>(x.size()) / channels, channels);
        CHECK(std::memcmp(x.data(), want.data(), x.size() * sizeof(float)) == 0);
        CHECK(l.limited_frames() == plain.limited && plain.limited > 1000);
        CHECK(plain.limited < x.size() / static_cast<std::size_t>(channels) - 10000);  // (the gain at 1 again at the end)
    }
    std::printf("limiter: against every window gone through, %s: %s\n", mode, g_failed == 0 ? "the same" : "FAILED");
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
    same_as_plain("to the nearest");
    std::fesetround(FE_TOWARDZERO);
#if defined(__SSE2__) || defined(_M_X64)
    _mm_setcsr(_mm_getcsr() | 0x8040);  // (no denormals: the games' thread, rac/ps2/ps2_fpu.h)
#endif
    same_as_plain("toward zero");
    std::printf("limiter: %s\n", g_failed == 0 ? "ok" : "FAILED");
    return g_failed != 0;
}
