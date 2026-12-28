#pragma once
// rac/audio/limiter.h — the high-precision mix's end (a game's Options > Sound > Mix: High Precision): a look-ahead peak
// limiter on the float output. Header-only, host code.
// From src/host/audio_limiter.h of rac1-native-game native/1.0 c49b96ba and main 4b03be95 (the same blob, last changed
// 67d74af2, 2026-11-06) and of rac3-native-game 508d412: the same code apart from the namespace (rac1, rac3::host). Moved
// here in stage A1 (docs/DESIGN.md section 7).
//
// The high-precision mix sums the voices, the reverb and the master volume in float without the SPU2's 16-bit clamps
// (Synth::Tick), so a loud scene can go past full scale where the original clips. Before the device (miniaudio's f32,
// whose system mixer would clip it again) the sum goes through this limiter: below its threshold (-0.2 dBFS) it leaves
// the samples untouched; above, it lowers the gain smoothly, the channels together, so that no sample passes the
// threshold. The gain is the minimum of each frame's needed gain over a 1 ms window (held, then released over ~80 ms),
// averaged over the same window, and applied to the samples delayed by that window (1 ms of latency, in this mode only):
// it reaches the needed gain by the time the loud frame comes out, without a step, so without a click.
//
// Host only; it sees only the output samples, never anything the game reads.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <utility>

namespace rac::audio {

class AudioLimiter {
public:
    static constexpr int kLook = 48;                     // 1 ms at 48 kHz: the look-ahead, the delay + 1
    static constexpr int kMaxCh = 8;
    static constexpr float kThreshold = 32768.0f * 0.977f;  // -0.2 dBFS, on the s16 scale

    // `frames` frames of `channels` interleaved floats (s16 scale), limited in place (delayed by kLook - 1 frames)
    void process(float* x, int frames, int channels) {
        if (channels != ch_) reset(channels);
        for (int i = 0; i < frames; ++i) {
            float* f = x + i * channels;
            float peak = 0.0f;
            for (int c = 0; c < channels; ++c) peak = std::max(peak, std::fabs(f[c]));
            peak_in_ = std::max(peak_in_, peak);
            if (peak > 32767.0f) ++over_frames_;
            const float need = peak > kThreshold ? kThreshold / peak : 1.0f;
            // (the window's least: gone through again only when it is the one that leaves)
            const float gone = std::exchange(need_[pos_], need);
            if (need <= least_) least_ = need;
            else if (gone == least_ && gone < 1.0f) least_ = *std::min_element(std::begin(need_), std::end(need_));
            const float h = least_;
            // held at the window's minimum; released towards it (up) over ~80 ms
            // (within 2e-4 of it, there: from 1.1e-4 on a step is less than half of what a float near 1 can tell, and the gain
            // would stay a hair under it for good)
            // (`next == rel_`: the same on a thread that rounds toward zero, where a step is lost from 2.3e-4 on)
            const float next = rel_ + (h - rel_) * kRelease;
            rel_ = h < rel_ || h - rel_ < 2e-4f || next == rel_ ? h : next;
            box_[pos_] = rel_;
            ones_ = rel_ == 1.0f ? std::min(ones_ + 1, kLook) : 0;
            float g = 1.0f;  // (48 / 48 exactly 1: untouched below the threshold)
            if (ones_ < kLook) {
                float sum = 0.0f;  // (always in the same order: a running sum would drift)
                for (float b : box_) sum += b;
                g = std::min(sum / static_cast<float>(kLook), 1.0f);
            }
            if (g < 1.0f) ++limited_frames_;
            for (int c = 0; c < channels; ++c) {
                float& d = delay_[pos_ * kMaxCh + c];
                const float in = f[c];
                d = in;
                f[c] = delay_[((pos_ + 1) % kLook) * kMaxCh + c] * g;  // (the frame of kLook - 1 frames ago)
            }
            pos_ = (pos_ + 1) % kLook;
        }
    }

    void reset(int channels) {
        ch_ = channels;
        pos_ = 0;
        rel_ = least_ = 1.0f;
        ones_ = kLook;
        std::fill(std::begin(need_), std::end(need_), 1.0f);
        std::fill(std::begin(box_), std::end(box_), 1.0f);
        std::fill(std::begin(delay_), std::end(delay_), 0.0f);
    }

    // (the counters since the start: the loudest sample before the limiter, the frames past full scale before it, the
    // frames it lowered)
    float peak_in() const { return peak_in_; }
    uint64_t over_frames() const { return over_frames_; }
    uint64_t limited_frames() const { return limited_frames_; }

private:
    static constexpr float kRelease = 1.0f / (0.080f * 48000.0f);
    int ch_ = 0;
    int pos_ = 0;
    float rel_ = 1.0f;
    float least_ = 1.0f;  // need_'s
    int ones_ = kLook;    // the last frames whose box_ is 1, up to kLook
    float need_[kLook] = {};
    float box_[kLook] = {};
    float delay_[kLook * kMaxCh] = {};
    float peak_in_ = 0.0f;
    uint64_t over_frames_ = 0, limited_frames_ = 0;
};

}  // namespace rac::audio
