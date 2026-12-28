#pragma once
// rac/audio/device_queue.h — the queue between a game's sound (pushed a vsync at a time, in the host's bursts) and the device
// (which pulls at its own clock). Header-only, host code, no device library: the device's callback calls pull.
// From rac3-native-game's src/host/audio_out.cpp (its ring, its Reader, pull; from rac1's), which Deadlocked had a stereo copy
// of; sample for sample the same (docs/audio-output.md).
//
// - a lock-free ring, one producer and one consumer: the callback takes no lock, so a game frame holding the sound's locks
//   can never make it late;
// - a target fill (the latency): 3 game frames (50 ms) to start, raised by one (up to 8) when the queue ran dry while the
//   game was running, lowered by half a frame after 20 s without running dry (never under 2);
// - the rate: read at 1 +- 0.5 % (linear interpolation) to keep the fill at the target;
// - running dry: what is left played, the last sample ramped to 0 over 2.5 ms, then silence until the queue is back at the
//   target, faded in; too much queued (a burst, a game run faster than real time): the excess skipped.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace rac::audio {

class DeviceQueue {
public:
    static constexpr int kFrame = 800;  // a game frame's samples (1/60 s at 48 kHz)
    static constexpr int kMaxCh = 8;

    // Emptied, for a device of `channels` samples a frame (1..8), s16 or f32 (full scale 1.0). With neither the device nor the
    // producer running. `now_ms`: here and below, any clock that only goes up. The target found so far is kept.
    void open(int channels, bool f32, double now_ms) {
        ch_ = std::clamp(channels, 1, kMaxCh);
        f32_ = f32;
        if (ring_.empty()) ring_.resize(kCap * kMaxCh);
        w_.store(0);
        r_.store(0);
        last_push_ms_.store(0.0);
        const int target = rd_.target;
        rd_ = Reader{};
        rd_.target = target;
        rd_.last_dry_ms = now_ms;
    }
    int channels() const { return ch_; }
    bool f32() const { return f32_; }

    // The producer: `frames` frames of channels() samples, s16 or floats on the s16 scale. What does not fit is dropped.
    template <class T>
    void push(const T* pcm, int frames, double now_ms) {
        last_push_ms_.store(now_ms, std::memory_order_relaxed);
        const std::uint64_t w = w_.load(std::memory_order_relaxed), r = r_.load(std::memory_order_acquire);
        const std::uint64_t n = std::min<std::uint64_t>(static_cast<std::uint64_t>(frames), kCap - (w - r));
        const std::uint64_t ch = static_cast<std::uint64_t>(ch_);
        for (std::uint64_t i = 0; i < n; ++i) {
            const std::uint64_t k = ((w + i) & (kCap - 1)) * ch;
            for (std::uint64_t c = 0; c < ch; ++c) ring_[k + c] = static_cast<float>(pcm[i * ch + c]);
        }
        w_.store(w + n, std::memory_order_release);
    }

    // The device's side: `frames` frames into `out`, in the device's form.
    void pull(void* out, int frames, double now_ms) {
        Reader& rd = rd_;
        const std::uint64_t w = w_.load(std::memory_order_acquire);
        std::uint64_t r = r_.load(std::memory_order_relaxed);
        std::int64_t fill = static_cast<std::int64_t>(w - r);
        if (rd.target - kFrame / 2 >= kMinTarget && now_ms - rd.last_dry_ms > 20000.0) {
            rd.target -= kFrame / 2;
            rd.last_dry_ms = now_ms;
        }
        if (!rd.primed) {
            if (fill < rd.target) {
                std::memset(out, 0, static_cast<std::size_t>(frames * ch_) * (f32_ ? sizeof(float) : sizeof(std::int16_t)));
                return;
            }
            rd.primed = true;
            rd.frac = 0.0;
            rd.ramp_in = kRamp;
            r = w - static_cast<std::uint64_t>(rd.target);  // (only the target's worth kept: the latency stays the target's)
            fill = rd.target;
            rd.fill_avg = static_cast<double>(fill);
        }
        rd.fill_avg = rd.fill_avg * 0.95 + static_cast<double>(fill) * 0.05;
        if ((fill > rd.target + 6 * kFrame || rd.fill_avg > rd.target + 4 * kFrame) && fill > rd.target) {  // too much queued
            r += static_cast<std::uint64_t>(fill - rd.target);
            fill = rd.target;
            rd.fill_avg = static_cast<double>(fill);
            rd.ramp_in = kRamp;
            skips_.fetch_add(1, std::memory_order_relaxed);
        }
        const double skew = std::clamp((rd.fill_avg - rd.target) / static_cast<double>(rd.target) * 0.01, -kMaxSkew, kMaxSkew);
        const double step = 1.0 + skew;
        double pos = rd.frac;
        int i = 0;
        for (; i < frames; ++i) {
            const std::uint64_t k = static_cast<std::uint64_t>(pos);
            if (static_cast<std::int64_t>(k + 1) >= fill) break;
            const double f = pos - static_cast<double>(k);
            for (int c = 0; c < ch_; ++c) {
                double v = at(r + k, c) * (1.0 - f) + at(r + k + 1, c) * f;
                if (rd.ramp_in > 0) v *= static_cast<double>(kRamp - rd.ramp_in) / kRamp;
                if (!f32_) v = static_cast<double>(std::clamp(std::lround(v), -32768L, 32767L));
                put(out, i * ch_ + c, v);
                rd.last[c] = v;
            }
            if (rd.ramp_in > 0) --rd.ramp_in;
            pos += step;
        }
        const std::uint64_t used = static_cast<std::uint64_t>(pos);
        rd.frac = pos - static_cast<double>(used);
        r_.store(r + std::min<std::uint64_t>(used, static_cast<std::uint64_t>(std::max<std::int64_t>(fill, 0))), std::memory_order_release);
        if (i < frames) {  // ran dry: the last sample ramped to 0, then silence
            for (int j = 0; i + j < frames; ++j) {
                const double a = j < kRamp ? 1.0 - static_cast<double>(j + 1) / kRamp : 0.0;
                for (int c = 0; c < ch_; ++c) put(out, (i + j) * ch_ + c, f32_ ? rd.last[c] * a : static_cast<double>(static_cast<std::int16_t>(rd.last[c] * a)));
            }
            for (double& l : rd.last) l = 0;
            rd.primed = false;
            if (now_ms - last_push_ms_.load(std::memory_order_relaxed) < 250.0) {  // (the game running: the host's jitter, not a pause)
                underruns_.fetch_add(1, std::memory_order_relaxed);
                rd.target = std::min(kMaxTarget, rd.target + kFrame);
                rd.last_dry_ms = now_ms;
            }
        }
    }

    // The frames queued (either side's thread, or another's as a hint).
    std::int64_t fill() const { return static_cast<std::int64_t>(w_.load(std::memory_order_relaxed) - r_.load(std::memory_order_acquire)); }
    // Since the start: the times it ran dry with the game running, the times it skipped the excess.
    std::uint64_t underruns() const { return underruns_.load(std::memory_order_relaxed); }
    std::uint64_t skips() const { return skips_.load(std::memory_order_relaxed); }

private:
    static constexpr std::uint64_t kCap = std::uint64_t{1} << 16;  // the ring: 65536 frames (1.37 s)
    static constexpr int kRamp = 120;                              // 2.5 ms: the fades at an underrun / resume / skip
    static constexpr double kMaxSkew = 0.005;                      // the rate control's limit (+- 0.5 %)
    static constexpr int kMinTarget = 2 * kFrame, kMaxTarget = 8 * kFrame, kStartTarget = 3 * kFrame;

    struct Reader {  // the device's side (its thread only)
        bool primed = false;
        double frac = 0.0;     // the read position's fraction past r_
        double fill_avg = -1;  // the fill, smoothed
        int target = kStartTarget;
        int ramp_in = 0;
        double last[kMaxCh] = {};  // the last sample played
        double last_dry_ms = 0;
    };

    double at(std::uint64_t i, int c) const { return ring_[(i & (kCap - 1)) * static_cast<std::uint64_t>(ch_) + static_cast<std::uint64_t>(c)]; }
    void put(void* p, int i, double v) const {
        if (f32_) static_cast<float*>(p)[i] = static_cast<float>(v * (1.0 / 32768.0));
        else static_cast<std::int16_t*>(p)[i] = static_cast<std::int16_t>(std::clamp(std::lround(v), -32768L, 32767L));
    }

    int ch_ = 2;
    bool f32_ = false;
    std::vector<float> ring_;  // on the s16 scale
    std::atomic<std::uint64_t> w_{0}, r_{0};
    std::atomic<double> last_push_ms_{0.0};
    std::atomic<std::uint64_t> underruns_{0}, skips_{0};
    Reader rd_;
};

}  // namespace rac::audio
