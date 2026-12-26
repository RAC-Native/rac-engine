// tests/sound/hold_test.cpp: a game's streams held while the mirror plays alone (snd989_stream_hold, <PREFIX>MIRROR_CATCHUP): the
// disc's longest VAG played as a stream, 2 s, then a stall of 1 s (held before each 1/60 s, let go after it, as snd989_mirror_alone
// does), then 1 s more. Heard: after the voices' volume smoothing (400 samples) the stall is silent -- not the held sample on and on,
// a level --, and no edge at its start or end bigger than the music's own from one sample to the next.
//   hold_test <disc's image>
#include "game/sound/989snd/player.h"
#include STREAMS_HEADER

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#include <cstdint>

namespace old = RAC_PS2_NS;

namespace {
constexpr std::uint64_t kSector = 2048;
std::ifstream g_file;
std::uint64_t g_file_bytes = 0;
bool read_at(std::uint64_t at, void* to, std::size_t n) {
    if (at + n > g_file_bytes) return false;
    g_file.clear(), g_file.seekg(static_cast<std::streamoff>(at));
    return static_cast<bool>(g_file.read(static_cast<char*>(to), static_cast<std::streamsize>(n)));
}
}  // namespace

namespace RAC_PS2_NS {
bool g_snd989_trace = false;
bool disc_read(std::uint32_t lba, std::uint32_t sectors, void* dst) { return read_at(lba * kSector, dst, sectors * kSector); }
bool disc_read_ee(std::uint32_t, std::uint32_t, std::uint32_t) { return true; }
void disc_will_need(std::uint32_t, std::uint32_t) {}
}  // namespace RAC_PS2_NS

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    g_file.open(argv[1], std::ios::binary | std::ios::ate);
    if (!g_file) return std::printf("[hold] no disc\n"), 2;
    g_file_bytes = static_cast<std::uint64_t>(g_file.tellg()) / kSector * kSector;
    // the longest VAG of the disc's first 2 GB that starts a sector (a level's music, most likely)
    std::uint64_t best_at = 0;
    std::uint32_t best_size = 0;
    {
        std::vector<char> b(64 << 20);
        for (std::uint64_t at = 0; at < std::min<std::uint64_t>(g_file_bytes, 2ull << 30); at += b.size()) {
            g_file.clear(), g_file.seekg(static_cast<std::streamoff>(at));
            g_file.read(b.data(), static_cast<std::streamsize>(b.size()));
            const auto n = static_cast<std::size_t>(g_file.gcount());
            for (std::size_t i = 0; i + 64 <= n; i += kSector) {
                if (std::memcmp(&b[i], "VAGp", 4) != 0) continue;
                const auto* p = reinterpret_cast<const std::uint8_t*>(&b[i]);
                const std::uint32_t size = std::uint32_t{p[12]} << 24 | std::uint32_t{p[13]} << 16 | std::uint32_t{p[14]} << 8 | p[15];
                const std::uint32_t rate = std::uint32_t{p[16]} << 24 | std::uint32_t{p[17]} << 16 | std::uint32_t{p[18]} << 8 | p[19];
                if (size < (64u << 20) && rate >= 22050 && rate <= 48000 && size > best_size) best_size = size, best_at = at + i;
            }
        }
    }
    if (best_size == 0) return std::printf("[hold] no VAG\n"), 2;
    snd::Player player;
#if STREAMS_GAME == 3
    player.SetGroupCurve(snd::VoiceManager::GroupCurve::SquaredGroup);
#endif
    old::Snd989Streams* const io = old::snd989_streams(true);
    const auto send = [&](std::uint32_t id, std::vector<std::uint32_t> w) {
        w.resize(8);
        std::int32_t a = 0;
        old::snd989_stream_command(io, player, id, w.data(), a);
        return a;
    };
    send(0x2a, {7, 0xa000});
    const std::int32_t h = send(0x2c, {static_cast<std::uint32_t>(best_at / kSector), 0, 0x400u << 16, 0, 0, 0, 0});
    if (h <= 1) return std::printf("[hold] the stream did not start (%d)\n", h), 1;
    std::vector<snd::s16Output> out;
    std::vector<snd::s16Output> blk(800);
    const int before = 120, stall = 60, after = 60;
    for (int f = 0; f < before + stall + after; ++f) {
        for (const std::uint32_t id : {0x19u, 0x30u, 0x31u, 0x32u, 0x4fu}) send(id, {static_cast<std::uint32_t>(h)});
        old::snd989_stream_update(io);
        const bool held = f >= before && f < before + stall;
        if (held) old::snd989_stream_hold(io, true);
        player.Tick(blk.data(), 800);
        if (held) old::snd989_stream_hold(io, false);
        old::snd989_stream_update(io);
#if STREAMS_GAME == 3
        if (!held) old::snd989_stream_vsync(io);
#endif
        out.insert(out.end(), blk.begin(), blk.end());
    }
    const auto at = [&](std::size_t i, int c) { return static_cast<int>(c == 0 ? out[i].left : out[i].right); };
    const std::size_t s0 = static_cast<std::size_t>(before) * 800, s1 = static_cast<std::size_t>(before + stall) * 800;
    int music_peak = 0, music_jump = 0, stall_level = 0, edge = 0;
    for (std::size_t i = 800; i < s0; ++i)
        for (int c = 0; c < 2; ++c) music_peak = std::max(music_peak, std::abs(at(i, c))), music_jump = std::max(music_jump, std::abs(at(i, c) - at(i - 1, c)));
    for (std::size_t i = s0 + 400; i < s1; ++i)
        for (int c = 0; c < 2; ++c) stall_level = std::max(stall_level, std::abs(at(i, c)));
    for (const std::size_t e : {s0, s1})
        for (std::size_t i = e - 4; i < e + 800; ++i)
            for (int c = 0; c < 2; ++c) edge = std::max(edge, std::abs(at(i, c) - at(i - 1, c)));
    std::printf("[hold] VAG at %llu (%u bytes): music peak %d, its biggest step %d; in the stall after 400 samples at most %d; at its edges a step of %d at most\n",
                static_cast<unsigned long long>(best_at), best_size, music_peak, music_jump, stall_level, edge);
    if (music_peak < 256) return std::printf("[hold] the stream was not heard\n"), 1;
    return stall_level == 0 && edge <= music_jump ? 0 : 1;
}
