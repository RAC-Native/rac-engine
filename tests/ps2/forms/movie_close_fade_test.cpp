// RAC_KNOB_MOVIE_CLOSE_FADE: what movie_hw_audio_take gives after movie_hw_close, on a made-up PSS (a sequence header, one sound
// track). Built with and without the knob (without: nothing after a close, as ever).
#include <rac/platform/platform.h>
#include <rac/ps2/movie_hw.h>

#include "check.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#if defined(RAC_PS2_MOVIE_CLOSE_FADE) && RAC_PS2_MOVIE_CLOSE_FADE
constexpr bool kFade = true;
#else
constexpr bool kFade = false;
#endif

namespace {
std::vector<uint8_t> g_disc;

void put32(std::vector<uint8_t>& v, uint32_t x) {
    for (int i = 0; i < 4; ++i) v.push_back(static_cast<uint8_t>(x >> (8 * i)));
}
void pes(std::vector<uint8_t>& v, uint8_t id, const std::vector<uint8_t>& body) {
    const size_t len = 3 + body.size();
    for (int b : {0, 0, 1, int{id}, static_cast<int>(len >> 8), static_cast<int>(len & 0xff), 0x80, 0, 0}) v.push_back(static_cast<uint8_t>(b));
    v.insert(v.end(), body.begin(), body.end());
}
// `units` interleave units of 0x200 bytes a channel (896 frames each) of loud noise, 48 kHz stereo
std::vector<uint8_t> movie(int units) {
    std::vector<uint8_t> v;
    pes(v, 0xe0, {0, 0, 1, 0xb3, 0x20, 0x01, 0xc0, 0x34, 0, 0, 0, 0, 0, 0, 0, 0});  // (512 x 448, 29.97)
    std::vector<uint8_t> t = {'S', 'S', 'h', 'd'};
    for (uint32_t x : {0x18u, 0x10u, 48000u, 2u, 0x200u, 0u, 0u}) put32(t, x);
    for (char c : {'S', 'S', 'b', 'd'}) t.push_back(static_cast<uint8_t>(c));
    put32(t, static_cast<uint32_t>(units) * 0x400);
    std::mt19937 rng(7);
    for (int b = 0; b < units * 0x40; ++b) {
        t.push_back(0), t.push_back(0);  // (shift 0, filter 0: a sample is its 4 bits << 12)
        for (int i = 0; i < 14; ++i) t.push_back(static_cast<uint8_t>(rng()));
    }
    for (size_t at = 0; at < t.size(); at += 2000) {
        std::vector<uint8_t> b = {0xff, 0xa1, 0, 0};
        b.insert(b.end(), t.begin() + static_cast<std::ptrdiff_t>(at), t.begin() + static_cast<std::ptrdiff_t>(std::min(at + 2000, t.size())));
        pes(v, 0xbd, b);
    }
    for (int b : {0, 0, 1, 0xb9}) v.push_back(static_cast<uint8_t>(b));
    return v;
}
uint32_t g_bytes = 0;
void insert(int units) {
    g_disc = movie(units);
    g_bytes = static_cast<uint32_t>(g_disc.size());
    g_disc.resize((g_disc.size() + 2047) / 2048 * 2048);
}
}  // namespace

namespace rac::platform {
void place_thread(ThreadKind) {}
}  // namespace rac::platform
namespace t {
bool disc_open(const std::string&) { return true; }
bool disc_is_open() { return true; }
bool disc_read(uint32_t lba, uint32_t sectors, void* dst) {
    if ((static_cast<size_t>(lba) + sectors) * 2048 > g_disc.size()) return false;
    std::memcpy(dst, g_disc.data() + static_cast<size_t>(lba) * 2048, static_cast<size_t>(sectors) * 2048);
    return true;
}
}  // namespace t

int main() {
    using namespace t;
    std::vector<int16_t> all, out(1600);
    // the tail after a close at frame `at`: the sound's next frames times a line down to 0
    auto tail_is = [&](size_t at, const int16_t* got, size_t n) {
        const size_t len = std::min<size_t>(240, all.size() / 2 - at);
        if (n != (kFade ? len : 0)) return false;
        for (size_t i = 0; i < n * 2; ++i)
            if (got[i] != std::lround(static_cast<float>(all[at * 2 + i]) * (1.0f - static_cast<float>(i / 2 + 1) / static_cast<float>(len)))) return false;
        return n == 0 || (got[n * 2 - 1] == 0 && got[n * 2 - 2] == 0);
    };
    insert(40);
    check(movie_hw_file_track(g_disc.data(), g_bytes, 0, all) && all.size() == 40 * 896 * 2, "the movie's sound decodes");
    auto play = [&](int vsyncs) {
        check(movie_hw_open(0, g_bytes, 0), "the movie opens");
        size_t at = 0;
        for (int i = 0; i < vsyncs; ++i) {
            const int n = movie_hw_audio_take(out.data(), 800);
            check(std::memcmp(out.data(), all.data() + at * 2, static_cast<size_t>(n) * 4) == 0, "the sound while it plays");
            at += static_cast<size_t>(n);
        }
        return at;
    };

    size_t at = play(5);
    movie_hw_close();
    int n = movie_hw_audio_take(out.data(), 800);
    check(tail_is(at, out.data(), static_cast<size_t>(n)), "skipped: the next 5 ms faded to 0");
    check(movie_hw_audio_take(out.data(), 800) == 0, "then nothing");
    check(!movie_hw_is_open() && movie_hw_audio_queued() == 0 && movie_hw_audio_seconds() < 0, "a closed movie for everything else");

    at = play(3);
    movie_hw_close();
    n = 0;
    for (int k, step = 100; (k = movie_hw_audio_take(out.data() + n * 2, step)) > 0; step = 30) n += k;
    check(tail_is(at, out.data(), static_cast<size_t>(n)), "the tail taken in pieces");

    at = play(3);
    movie_hw_close();
    movie_hw_close();
    n = movie_hw_audio_take(out.data(), 800);
    check(tail_is(at, out.data(), static_cast<size_t>(n)), "closed twice: the tail once");

    play(0);
    movie_hw_close();
    check(movie_hw_audio_take(out.data(), 800) == 0, "closed before its sound began: nothing");

    play(3);
    movie_hw_close();
    at = play(1);  // (its first samples checked: not the last one's tail)
    movie_hw_close();
    n = movie_hw_audio_take(out.data(), 800);
    check(tail_is(at, out.data(), static_cast<size_t>(n)), "another movie opened before the tail was taken: its own tail");

    play(46);  // (40 x 896 frames: all of them taken)
    movie_hw_close();
    check(movie_hw_audio_take(out.data(), 800) == 0, "ended: nothing");

    insert(1);  // (896 frames: 96 left after a vsync)
    check(movie_hw_file_track(g_disc.data(), g_bytes, 0, all) && all.size() == 896 * 2, "the short movie's sound decodes");
    at = play(1);
    movie_hw_close();
    n = movie_hw_audio_take(out.data(), 800);
    check(tail_is(at, out.data(), static_cast<size_t>(n)), "near its end: what is left, down to 0");
    return done(kFade ? "movie_close_fade" : "movie_close_fade, the knob unset");
}
