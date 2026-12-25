// rac/audio/vsync_mix.h and device_queue.h: each output's form out of the mirror, and the queue over a steady game, a stall,
// a pause, a burst and two threads.
#include <rac/audio/device_queue.h>
#include <rac/audio/vsync_mix.h>

#include <check.h>

#include <atomic>
#include <thread>

using rac::audio::DeviceQueue;
using rac::audio::VsyncMix;

namespace {

// A mirror that gives each output a value of its own, and refuses what was not asked for.
struct Mirror {
    int channels = 2;
    bool hp = false;
    bool operator()(std::int16_t* pcm, std::int16_t* multi, int ch, float* f, float* f_multi) const {
        const bool wide = channels > 2;
        CHECK(pcm != nullptr && ch == channels);
        CHECK((multi != nullptr) == (wide && !hp) && (f != nullptr) == hp && (f_multi != nullptr) == (wide && hp));
        for (int i = 0; i < 800; ++i) {
            for (int c = 0; c < 2; ++c) pcm[i * 2 + c] = static_cast<std::int16_t>(100 + c);
            for (int c = 0; c < ch; ++c) {
                if (multi != nullptr) multi[i * ch + c] = static_cast<std::int16_t>(200 + c);
                if (f_multi != nullptr) f_multi[i * ch + c] = 300.5f + static_cast<float>(c);
            }
            for (int c = 0; c < 2 && f != nullptr; ++c) f[i * 2 + c] = 400.5f + static_cast<float>(c);
        }
        return true;
    }
};

void mix_forms() {
    CHECK(rac::audio::output_channels(6) == 6 && rac::audio::output_channels(8) == 8);
    for (const int n : {-1, 0, 1, 2, 3, 5, 7, 9}) CHECK(rac::audio::output_channels(n) == 2);
    static VsyncMix m;
    for (const int ch : {2, 6, 8})
        for (const bool hp : {false, true}) {
            m.set(ch, hp);
            CHECK(m.channels() == ch && m.high_precision() == hp && m.bytes() == static_cast<std::size_t>(800 * ch * (hp ? 4 : 2)));
            m.alone(Mirror{ch, hp});
            CHECK(m.next(Mirror{ch, hp}));
            const void* d = m.device();
            for (int c = 0; c < ch; ++c) {
                const std::size_t i = static_cast<std::size_t>(799 * ch + c);
                if (hp) CHECK(static_cast<const float*>(d)[i] == ((ch > 2 ? 300.5f : 400.5f) + static_cast<float>(c)) / 32768.0f);
                else CHECK(static_cast<const std::int16_t*>(d)[i] == (ch > 2 ? 200 : 100) + c);
            }
            CHECK(!m.next([](auto...) { return false; }));  // no vsync: the last one stays
            CHECK(hp || m.s16()[0] == (ch > 2 ? 200 : 100));
        }
    // louder than full scale: limited, not clipped, over the calls
    m.set(2, true);
    for (int n = 0; n < 3; ++n)
        m.next([](std::int16_t*, std::int16_t*, int, float* f, float*) {
            for (int i = 0; i < 1600; ++i) f[i] = i % 2 == 0 ? 60000.0f : -30000.0f;
            return true;
        });
    const float* f = static_cast<const float*>(m.device());
    CHECK(f[0] <= 0.978f && f[0] > 0.97f && f[1] == -f[0] / 2.0f);
}

template <class T>
std::vector<T> vsync(int ch, T v) {
    return std::vector<T>(static_cast<std::size_t>(800 * ch), v);
}

void queue_steady() {
    for (const int ch : {2, 6, 8})
        for (const bool f32 : {false, true}) {
            DeviceQueue q;
            q.open(ch, f32, 0.0);
            std::vector<float> out(static_cast<std::size_t>(800 * ch));
            const auto first = [&] { return f32 ? out[0] : static_cast<float>(reinterpret_cast<const std::int16_t*>(out.data())[0]) / 32768.0f; };
            double t = 0.0;
            const std::vector<std::int16_t> pcm = vsync<std::int16_t>(ch, 8192);
            q.push(pcm.data(), 800, t);
            q.pull(out.data(), 800, t);
            CHECK(first() == 0.0f);  // silence until three game frames are queued
            for (int i = 0; i < 2; ++i) q.push(pcm.data(), 800, t);
            for (int i = 0; i < 600; ++i) {
                q.pull(out.data(), 800, t += 1000.0 / 60.0);
                q.push(pcm.data(), 800, t);
                if (i > 0) CHECK(first() == 0.25f);
            }
            CHECK(q.underruns() == 0 && q.skips() == 0 && q.fill() >= 2 * 800 && q.fill() <= 4 * 800);
        }
}

void queue_stall_and_burst() {
    DeviceQueue q;
    q.open(2, false, 0.0);
    std::vector<std::int16_t> out(1600);
    const std::vector<std::int16_t> pcm = vsync<std::int16_t>(2, 10000);
    double t = 0.0;
    for (int i = 0; i < 3; ++i) q.push(pcm.data(), 800, t);
    for (int i = 0; i < 4; ++i) q.pull(out.data(), 800, t += 16.0);
    CHECK(q.underruns() == 1 && out[1598] == 0);  // the game late: faded to silence
    int last = 10000;
    bool smooth = true;
    for (std::size_t i = 0; i < out.size(); i += 2) smooth = smooth && std::abs(out[i] - last) < 200, last = out[i];
    CHECK(smooth);
    for (int i = 0; i < 3; ++i) q.push(pcm.data(), 800, t);
    q.pull(out.data(), 800, t);
    CHECK(out[1598] == 0);  // the target is a frame higher now
    q.push(pcm.data(), 800, t);
    q.pull(out.data(), 800, t);
    CHECK(out[0] == 0 && out[1598] == 10000);  // back, faded in
    for (int i = 0; i < 12; ++i) q.push(pcm.data(), 800, t);
    q.pull(out.data(), 800, t);
    CHECK(q.skips() == 1 && q.fill() <= 4 * 800);
    for (int i = 0; i < 8; ++i) q.pull(out.data(), 800, t += 1000.0);
    CHECK(q.underruns() == 1);  // a pause is no underrun
    for (int i = 0; i < 200; ++i) q.push(pcm.data(), 800, t);  // more than the ring holds
    CHECK(q.fill() == 65536);
    q.open(6, true, t);
    CHECK(q.fill() == 0 && q.channels() == 6 && q.f32());
}

void queue_threads() {
    DeviceQueue q;
    q.open(2, false, 0.0);
    std::atomic<bool> done{false};
    std::thread game([&] {
        const std::vector<std::int16_t> pcm = vsync<std::int16_t>(2, 1234);
        for (int i = 0; i < 4000; ++i) {
            // (more than the longest target, 8 vsyncs, which a slow machine reaches: under it the reader would wait for more, for good)
            while (q.fill() > 10 * 800) std::this_thread::yield();
            q.push(pcm.data(), 800, 1.0);
        }
        done = true;
    });
    std::vector<std::int16_t> out(960);
    bool in_range = true;
    while (!done) {
        q.pull(out.data(), 480, 1.0);
        for (const std::int16_t v : out) in_range = in_range && v >= 0 && v <= 1234;
    }
    game.join();
    CHECK(in_range);
}

}  // namespace

int main() {
    mix_forms();
    queue_steady();
    queue_stall_and_burst();
    queue_threads();
    return finish("audio_out_test");
}
