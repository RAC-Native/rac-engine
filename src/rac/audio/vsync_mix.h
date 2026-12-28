#pragma once
// rac/audio/vsync_mix.h — one vsync of the game's sound in the form the device takes: Stereo, 5.1 or 7.1 (a game's Options >
// Sound > Speakers), the original's 16-bit mix or the high-precision one (Audio Mix), limited. Header-only, host code.
// What rac3-native-game's audio thread does around snd989_mirror_next / snd989_mirror_alone (its src/host/audio_out.cpp
// iop_loop, M20, from rac1's), for the games whose output was stereo alone (docs/audio-output.md).

#include <rac/audio/limiter.h>

#include <cstddef>
#include <cstdint>

namespace rac::audio {

// The channels of an output asked for: 6 (5.1) or 8 (7.1), anything else 2.
constexpr int output_channels(int asked) { return asked == 6 || asked == 8 ? asked : 2; }

class VsyncMix {
public:
    static constexpr int kFrames = 800;  // 1/60 s at 48 kHz

    // The output's form; the limiter starts again. With no render under way.
    void set(int channels, bool high_precision) {
        ch_ = output_channels(channels);
        hp_ = high_precision;
        limiter_.reset(ch_);
    }
    int channels() const { return ch_; }
    bool high_precision() const { return hp_; }
    std::size_t bytes() const { return static_cast<std::size_t>(kFrames * ch_) * (hp_ ? sizeof(float) : sizeof(std::int16_t)); }

    // One vsync rendered by `mirror`, called as snd989_mirror_next is: (pcm, multi, channels, hp, hp_multi). What it returns is
    // returned: false, no vsync, and the last one stays.
    template <class Mirror>
    bool next(Mirror&& mirror) {
        const bool wide = ch_ > 2;
        if (!mirror(pcm_, wide && !hp_ ? multi_ : nullptr, ch_, hp_ ? f_ : nullptr, wide && hp_ ? f_multi_ : nullptr)) return false;
        if (hp_) limiter_.process(wide ? f_multi_ : f_, kFrames, ch_);
        return true;
    }
    // The same for a mirror that always renders (snd989_mirror_alone).
    template <class Mirror>
    void alone(Mirror&& mirror) {
        next([&](std::int16_t* p, std::int16_t* m, int c, float* h, float* hm) {
            mirror(p, m, c, h, hm);
            return true;
        });
    }

    // The vsync's samples, interleaved, on the s16 scale: s16() without the high precision, f32() with it.
    const std::int16_t* s16() const { return ch_ > 2 ? multi_ : pcm_; }
    const float* f32() const { return ch_ > 2 ? f_multi_ : f_; }
    // As a device of floats takes them (full scale 1.0), or the s16 as they are: bytes() of them. Valid until the next call.
    const void* device() {
        if (!hp_) return s16();
        const float* f = f32();
        for (int i = 0; i < kFrames * ch_; ++i) out_[i] = f[i] * (1.0f / 32768.0f);
        return out_;
    }

private:
    static constexpr int kMaxCh = AudioLimiter::kMaxCh;
    int ch_ = 2;
    bool hp_ = false;
    AudioLimiter limiter_;
    std::int16_t pcm_[kFrames * 2] = {};
    std::int16_t multi_[kFrames * kMaxCh] = {};
    float f_[kFrames * 2] = {};
    float f_multi_[kFrames * kMaxCh] = {};
    float out_[kFrames * kMaxCh] = {};
};

}  // namespace rac::audio
