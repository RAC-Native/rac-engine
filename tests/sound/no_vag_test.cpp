// tests/sound/no_vag_test.cpp: a form's play command (0x2c) at a place that holds no VAG (rac2 #118: one line of Joba's arena is an AIFF
// file on the American disc). The game's side here is the one the games have, as rac1's port reads it (music_streams.cpp): the
// reply 0 to a line has it asked for again at once, and stopping all the sound waits until the line has another answer. So the play has
// to answer a handle, and the line to go the way of any other: started, on after its pause, over, its slot free. No disc, no bank.
#include "game/sound/989snd/player.h"
#include <rac/ps2/snd989_stream.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace old = RAC_PS2_NS;

namespace {
constexpr std::uint32_t kSector = 2048, kVag = 10, kNone = 40, kAiff = 50, kPast = 1000, kBlocks = 2000;
std::vector<std::uint8_t> g_disc(100 * kSector, 0x18);
int g_failed = 0;
#define CHECK(x) \
    if (!(x)) std::printf("[no vag] line %d: %s\n", __LINE__, #x), ++g_failed
}  // namespace

namespace RAC_PS2_NS {
bool g_snd989_trace = false;
bool disc_read(std::uint32_t lba, std::uint32_t sectors, void* dst) {
    if ((std::uint64_t{lba} + sectors) * kSector > g_disc.size()) return false;
    std::memcpy(dst, &g_disc[lba * kSector], sectors * kSector);
    return true;
}
bool disc_read_ee(std::uint32_t, std::uint32_t, std::uint32_t) { return true; }
void disc_will_need(std::uint32_t, std::uint32_t) {}
}  // namespace RAC_PS2_NS

int main() {
    std::uint8_t* const v = &g_disc[kVag * kSector];
    std::memset(v, 0, 0x30 + kBlocks * 16);
    std::memcpy(v, "VAGp", 4);
    v[0xe] = kBlocks * 16 >> 8, v[0xf] = kBlocks * 16 & 0xff, v[0x12] = 48000 >> 8, v[0x13] = 48000 & 0xff;
    for (std::uint32_t b = 0; b < kBlocks; ++b) std::memset(v + 0x30 + b * 16 + 2, 0x11, 14);

    std::memcpy(&g_disc[kAiff * kSector], "FORM\0\x05\x9a\0AIFFCOMM\0\0\0\x12", 20);

    snd::Player player;
    old::Snd989Streams* const io = old::snd989_streams(true);
    const auto send = [&](std::uint32_t id, std::vector<std::uint32_t> w) {
        w.resize(8);
        std::int32_t a = 0;
        old::snd989_stream_command(io, player, id, w.data(), a);
        return a;
    };
    int heard = 0;
    const auto frames = [&](int n) {
        std::vector<snd::s16Output> out(800);
        for (heard = 0; n-- > 0;) {
            player.Tick(out.data(), 800);
            old::snd989_stream_update(io);
#if STREAMS_GAME == 3
            old::snd989_stream_vsync(io);
#endif
            for (const auto& s : out) heard += s.left != 0 || s.right != 0;
        }
    };
    const auto live = [&] { return !old::snd989_stream_describe(io).empty(); };
    // a line as the games ask for it: held (flag 1), in group 2; again while the answer is 0
    const auto line = [&](std::uint32_t at, std::uint32_t right, std::uint32_t flags, int& asked) {
        std::int32_t h = 0;
        for (asked = 0; h == 0 && asked < 1000; ++asked) h = send(0x2c, {at, right, 0x400u << 16, 0, 2, 0, flags});
        return static_cast<std::uint32_t>(h);
    };
    // as the games follow a line, a frame at a time: seen to have started and with time left, less and less, then over
    const auto plays_and_ends = [&](std::uint32_t h) {
        int n = 0;
        for (std::int32_t left = 1 << 20; send(0x19, {h}) != 0 && n < 100; ++n) {
            const std::int32_t now = send(0x32, {h});
            if (now > left || (n > 0 && n < 28 && (now <= 0 || send(0x4f, {h}) != 1))) return false;
            left = now;
            frames(1);
            if (heard != 0) return false;
        }
        return n >= 28 && n < 40 && send(0x4f, {h}) == -1 && !live();
    };
    CHECK(send(0x2a, {2, 0x4000}) == 1);
    int asked = 0;
    for (const std::uint32_t at : {kNone, kAiff, kPast})  // (no VAG there; another kind of file; past the disc's end)
        for (const std::uint32_t right : {0u, kVag})
            for (const std::uint32_t flags : {0x21u, 0x25u})  // (0x25: looped)
                for (int again = 0; again < 3; ++again) {
                    const std::uint32_t h = line(at, right, flags, asked);
                    CHECK(asked == 1 && old::snd989_is_stream_handle(h));
                    CHECK(send(0x30, {h}) == 0 && send(0x31, {h}) == 511 && send(0x32, {h}) == 511);  // (half a second, in 1/1024 s)
                    frames(30);
                    CHECK(send(0x4f, {h}) == 1 && send(0x19, {h}) == static_cast<std::int32_t>(h) && heard == 0);  // (started, held)
                    CHECK(send(0x32, {h}) == 511);
                    send(0x2e, {h});
                    CHECK(plays_and_ends(h));
                }
    // not held: it starts by itself, and is not over before the game has seen it
    for (const std::uint32_t flags : {0x20u, 0x24u}) CHECK(plays_and_ends(line(kAiff, 0, flags, asked)));
    // stopped while held; then a line there is, after it, heard; one queued after that at no VAG: over with it
    const std::uint32_t held = line(kNone, 0, 0x21, asked);
    send(0x15, {held});
    CHECK(!live());
    const std::uint32_t h = line(kVag, 0, 0x20, asked);
    CHECK(asked == 1 && send(0x31, {h}) > 0 && send(0x2c, {kNone, 0, 0x400u << 16, 0, 2, h, 0x20}) == 1);
    frames(10);
    CHECK(heard > 7000 && live());
    frames(100);
    CHECK(!live());
    // 0 is still the answer when no stream is free
    CHECK(line(kNone, 0, 0x21, asked) != 0 && line(kVag, 0, 0x21, asked) != 0 && line(kVag, 0, 0x21, asked) == 0);
    std::printf("[no vag] rac%d's form: %s\n", STREAMS_GAME, g_failed == 0 ? "a silent line, asked for once: ok" : "NOT AS EXPECTED");
    return g_failed != 0;
}
