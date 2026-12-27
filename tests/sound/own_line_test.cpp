// tests/sound/own_line_test.cpp: a spoken line heard in this machine's own language (snd989_own_line, rac1's form): the game's IOP
// is as without it, sample for sample and in what it answers; the mirror plays the own line to its end, the next line stops one
// still heard, and a state of the network's goes on with it. The lines are made up here: no disc.
#include <rac/ps2/ee_memory.h>
#include <rac/ps2/snd989_iop.h>
#include <rac/ps2/sif_rpc.h>

#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace {
constexpr std::uint32_t kSector = 2048, kRate = 24000;
std::vector<std::uint8_t> g_disc;
std::map<std::uint32_t, RAC_PS2_NS::SifRpcServer> g_servers;
int g_bad = 0;
void check(bool ok, const char* what) {
    std::printf("[own line] %s: %s\n", ok ? "ok" : "FAIL", what);
    g_bad += !ok;
}
// a line of `tenths` / 10 s at `sector`, its sound of its own
void line(std::uint32_t sector, int tenths, std::uint32_t seed) {
    const std::uint32_t size = kRate / 280 * static_cast<std::uint32_t>(tenths) * 16;
    if (g_disc.size() < (sector + 1) * kSector + size) g_disc.resize((sector + 2) * kSector + size / kSector * kSector + kSector);
    std::uint8_t* p = &g_disc[sector * kSector];
    const auto be = [&](int at, std::uint32_t v) {
        for (int i = 0; i < 4; ++i) p[at + i] = static_cast<std::uint8_t>(v >> (24 - 8 * i));
    };
    std::memcpy(p, "VAGp", 4);
    be(4, 4), be(12, size), be(16, kRate);
    for (std::uint32_t i = 0; i < size; ++i) {
        seed = seed * 1664525 + 1013904223;
        p[0x30 + i] = i % 16 == 0 ? 4 : i % 16 == 1 ? 0 : static_cast<std::uint8_t>(seed >> 24);
    }
}
}  // namespace

namespace RAC_PS2_NS {
bool disc_read(std::uint32_t lba, std::uint32_t sectors, void* dst) {
    if ((std::uint64_t{lba} + sectors) * kSector > g_disc.size()) return false;
    std::memcpy(dst, &g_disc[lba * kSector], sectors * kSector);
    return true;
}
bool disc_read_ee(std::uint32_t, std::uint32_t, std::uint32_t) { return true; }
void disc_will_need(std::uint32_t, std::uint32_t) {}
void movie_hw_audio_add(int16_t*, const int16_t*, int, float, float) {}
void movie_hw_audio_add_f(float*, int, const int16_t*, int, float, float) {}
void sif_rpc_register(std::uint32_t sid, SifRpcServer server) { g_servers[sid] = std::move(server); }

namespace {
std::uint32_t send(std::uint32_t id, const std::vector<std::uint32_t>& w) {
    for (std::uint32_t i = 0; i < 16; ++i) ee_write<std::uint32_t>(0x100 + i * 4, i < w.size() ? w[i] : 0);
    g_servers.at(0x123456)(id, 0x100, 64, 0x200, 16);
    return ee_read<std::uint32_t>(0x204);
}
std::uint32_t play(std::uint32_t sector) { return send(0x2c, {sector, 0, 0x400u << 16, 0, 2, 0, 0}); }
struct Heard {
    std::vector<int16_t> game, mirror;
    std::string told;
    void frames(int n, std::uint32_t handle) {
        for (; n > 0; --n) {
            int16_t a[1600], b[1600];
            told += std::to_string(send(0x19, {handle})) + "/" + std::to_string(send(0x32, {handle})) + " " + snd989_iop_describe() + "\n";
            snd989_iop_render(a, 800);
            snd989_mirror_vsync(nullptr, 0, 0, 0, nullptr);
            snd989_mirror_next(b);
            game.insert(game.end(), a, a + 1600), mirror.insert(mirror.end(), b, b + 1600);
        }
    }
};
// 6 s from the start of `first`, then `second`; `reset`: a state of the network's half a second in (one read to its end by then is
// cut by it, as ever)
Heard scene(std::uint32_t first, std::uint32_t second, bool reset) {
    snd989_iop_net_reset(std::vector<std::uint8_t>(8));  // (every stream stopped)
    Heard h;
    h.frames(30, 0);  // (the voices' ends)
    h.game.clear(), h.mirror.clear(), h.told.clear();
    const std::uint32_t a = play(first);
    h.frames(30, a);
    if (reset) snd989_iop_net_reset(snd989_iop_net_table());
    h.frames(330, a);
    const std::uint32_t b = play(second);
    h.frames(20, b);
    return h;
}
int run() {
    line(0, 50, 1), line(100, 80, 2), line(200, 10, 3), line(300, 10, 4);
    snd989_mirror_enable();
    snd989_iop_start();
    send(0x2a, {7, 0xa000});
    for (const bool reset : {false, true}) {
        std::printf("[own line] %s\n", reset ? "with a state of the network's in the middle" : "two lines");
        const Heard same = scene(0, 200, reset), theirs = scene(100, 300, reset);
        // (after a state the mirror plays on untouched, not from the block the game starts at again)
        if (!reset) check(same.game == same.mirror, "without an own line the mirror is the game");
        snd989_own_line(0, 0);
        snd989_own_line(200, 300);
        // (sector 0 is "every one": the first line stands at 400 too)
        line(400, 50, 1);
        const Heard plain = scene(400, 200, reset);
        snd989_own_line(400, 100);
        const Heard own = scene(400, 200, reset);
        check(own.game == same.game, "the game's sound is the session's");
        check(own.told == plain.told, "so are its answers and its state");
        const std::size_t n = 360 * 1600;
        check(std::equal(own.mirror.begin(), own.mirror.begin() + n, theirs.mirror.begin()), "heard: the own line, past the session's end");
        check(snd989_streams_describe(true) == "2:12c", ("heard next: its own line alone (" + snd989_streams_describe(true) + ")").c_str());
        snd989_own_line(0, 0);
        check(scene(400, 200, reset).mirror == same.mirror, "forgotten: the session's again");
    }
    snd989_iop_stop();
    std::printf("[own line] %s\n", g_bad ? "FAILED" : "all as expected");
    return g_bad != 0;
}
}  // namespace
}  // namespace RAC_PS2_NS

int main() { return RAC_PS2_NS::run(); }
