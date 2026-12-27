// tests/sound/speed_test.cpp: RAC3's form of the IOP's mirror with the game over x1.00 (snd989_mirror_set_speed): 60 vsyncs a second
// reach it at every speed over it, none is left out at x1.00 and under, none that carries a movie's samples, never two in a row, and
// the queue ends empty. No bank, no disc.
#include <rac/ps2/snd989_iop.h>
#include <rac/ps2/snd989_stream.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace old = RAC_PS2_NS;
namespace {
bool g_movie = false;
}
namespace RAC_PS2_NS {
std::uint8_t* iop_ram() {
    static std::uint8_t ram[2 << 20];
    return ram;
}
bool disc_read(std::uint32_t, std::uint32_t, void*) { return false; }
bool disc_read_ee(std::uint32_t, std::uint32_t, std::uint32_t) { return false; }
void disc_will_need(std::uint32_t, std::uint32_t) {}
int movie_hw_audio_take(std::int16_t* dst, int frames) {
    if (!g_movie) return 0;
    std::memset(dst, 0, static_cast<std::size_t>(frames) * 4);
    return frames;
}
void movie_hw_audio_add(std::int16_t*, const std::int16_t*, int, float, float) {}
void movie_hw_audio_add_f(float*, int, const std::int16_t*, int, float, float) {}
}  // namespace RAC_PS2_NS

int main() {
    int bad = 0;
    old::snd989_mirror_enable();
    old::snd989_iop_start();
    const auto run = [&](double speed, bool movie, int vsyncs, int want) {
        g_movie = movie;
        old::snd989_mirror_set_speed(1.0);
        old::snd989_iop_vsync();  // (what was owed at the speed before: gone)
        static std::int16_t out[800 * 2];
        while (old::snd989_mirror_next(out)) {}
        old::snd989_mirror_set_speed(speed);
        const std::uint64_t before = old::snd989_mirror_left_out();
        int heard = 0, in_a_row = 0, most = 0;
        for (int i = 0; i < vsyncs; ++i) {
            old::snd989_iop_vsync();
            int n = 0;
            while (old::snd989_mirror_next(out)) ++n;
            heard += n;
            in_a_row = n == 0 ? in_a_row + 1 : 0;
            most = in_a_row > most ? in_a_row : most;
        }
        const int left = static_cast<int>(old::snd989_mirror_left_out() - before);
        const bool ok = std::abs(heard - want) <= 1 && heard + left == vsyncs && most <= 1 && old::snd989_mirror_queued() == 0;
        std::printf("[speed] x%.2f%s: %d vsyncs of the game, %d played, %d left out, %d in a row at most: %s\n", speed, movie ? " with a movie" : "", vsyncs, heard,
                    left, most, ok ? "ok" : "NOT AS EXPECTED");
        bad += !ok;
    };
    run(1.0, false, 600, 600);
    run(0.5, false, 300, 300);
    run(1.1, false, 660, 600);
    run(1.2, false, 720, 600);
    run(1.2, true, 720, 720);
    old::snd989_iop_stop();
    return bad != 0;
}
