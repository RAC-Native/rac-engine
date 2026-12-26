// tests/audio: the music and speech from their files (rac/sound/streams.h). Each VAG here holds one level all along, so what is heard says
// which one plays, on which side, and where one ends.
#include "game/sound/989snd/player.h"
#include <rac/sound/streams.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

using rac::sound::Reader;
using rac::sound::Streams;
using rac::sound::StreamRules;
using rac::sound::Vag;
using Bytes = std::vector<std::uint8_t>;

namespace {
int g_failed = 0;
#define CHECK(x) ((x) ? void(0) : void((std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x), ++g_failed)))
constexpr int kTick = 800, kBuffer = 0xa000;  // (1/60 s; what the games give a stream)

// A disc: VAGs each at a sector's start
struct Disc {
    Bytes d = Bytes(2048, 0xee);
    // `blocks` of 28 samples at level `four` (-8..7, of 8); `right` != 99: two channels in one VAG, in turns of 0x800 bytes
    std::uint64_t vag(int blocks, int four, std::uint32_t rate = 48000, int right = 99) {
        const std::uint64_t at = d.size();
        const std::uint32_t size = static_cast<std::uint32_t>(blocks) * 16;
        const auto be = [](std::uint32_t v, std::uint8_t* p) { p[0] = static_cast<std::uint8_t>(v >> 24), p[1] = static_cast<std::uint8_t>(v >> 16), p[2] = static_cast<std::uint8_t>(v >> 8), p[3] = static_cast<std::uint8_t>(v); };
        Bytes h(0x30, 0);
        std::memcpy(h.data(), "VAGp", 4);
        be(size, &h[0xc]), be(rate, &h[0x10]);
        if (right != 99) h[0x1e] = 2;
        d.insert(d.end(), h.begin(), h.end());
        const auto put = [&](int n, int v) {
            Bytes b(16, static_cast<std::uint8_t>((v & 15) * 0x11));
            b[0] = b[1] = 0;  // (as it is: no shift, no filter)
            for (; n > 0; --n) d.insert(d.end(), b.begin(), b.end());
        };
        if (right == 99) put(blocks, four);
        else
            for (int k = 0; k < blocks; k += 128) put(128, four), put(128, right);
        d.resize((d.size() + 2047) / 2048 * 2048, 0xee);
        return at;
    }
};

struct Heard {
    std::vector<snd::s16Output> all;
    // the levels heard, one a run of the same (transitions of a few samples left out): "4:48000 -2:100"
    struct Run {
        int left, right, frames;
    };
    std::vector<Run> runs(int full = 4096) const {
        std::vector<Run> r;
        const auto level = [&](int v) { return (v + (v < 0 ? -full / 2 : full / 2)) / full; };
        for (const auto& s : all) {
            const int l = level(s.left), t = level(s.right);
            if (r.empty() || r.back().left != l || r.back().right != t) r.push_back({l, t, 0});
            ++r.back().frames;
        }
        std::vector<Run> out;
        for (const Run& x : r) {
            if (x.frames < 12) continue;
            if (!out.empty() && out.back().left == x.left && out.back().right == x.right) out.back().frames += x.frames;
            else out.push_back(x);
        }
        return out;
    }
};

// A game's sound: the disc read as slowly as `late` says (us at most)
struct Game {
    snd::Player player;
    std::shared_ptr<Reader> reader;
    std::unique_ptr<Streams> streams;
    explicit Game(const Disc& disc, StreamRules rules = rac::sound::kRac2Streams, int late = 0, std::uint64_t bad_from = ~0ull) {
        reader = std::make_shared<Reader>(rac::sound::StreamSource{[d = disc.d, late, bad_from](std::uint64_t at, void* to, std::size_t n) {
                                                                       if (late != 0) std::this_thread::sleep_for(std::chrono::microseconds(std::rand() % late));
                                                                       if (at + n > d.size() || at + n > bad_from) return false;
                                                                       std::memcpy(to, d.data() + at, n);
                                                                       return true;
                                                                   },
                                                                   disc.d.size()}, 8);
        streams = std::make_unique<Streams>(reader, player, rules);
        streams->init(4, kBuffer);
    }
    void run(int ticks, Heard* heard = nullptr) {
        for (; ticks > 0; --ticks) {
            snd::s16Output x[kTick];
            streams->update();
            player.Tick(x, kTick);
            streams->vsync();
            if (heard != nullptr) heard->all.insert(heard->all.end(), x, x + kTick);
        }
        streams->update();
    }
};
bool near(int a, int b, int by) { return std::abs(a - b) <= by; }

// what one at full volume in the middle is heard at, for a VAG at level 1
int full_level(int four) {
    Disc d;
    const std::uint64_t a = d.vag(3000, 4);
    Game g(d);
    Heard h;
    g.streams->play({a}, 127, 0, 1);
    g.run(20, &h);
    CHECK(h.all.back().left == h.all.back().right && h.all.back().left > 2000);
    return h.all.back().left / 4 * four;
}

void one_after_another(int unit) {
    Disc d;
    const std::uint64_t a = d.vag(3000, 4), b = d.vag(2500, -3), c = d.vag(1500, 7, 24000), none = d.vag(10, 0) + 16;
    Game g(d);
    Heard h;
    Streams& s = *g.streams;
    const std::uint32_t m = s.play({a}, 127, 0, 1);
    CHECK(m != 0 && s.playing(m) && s.started(m) && s.list().size() == 1 && s.list()[0].at == a && s.list()[0].group == 1);
    CHECK(s.queue(m, {b}) && s.queue(m, {b}) && !s.queue(m + 1, {b}) && !s.queue(0, {b}));
    int last = -1;
    CHECK(s.time(m).length == 3000 * 28 * 1024 / 48000);
    for (int i = 0; i < 320; ++i) {
        g.run(1, &h);
        last = s.playing(m) ? i : last;
    }
    const std::vector<Heard::Run> r = h.runs(unit);
    CHECK(r.size() >= 3 && r[0].left == 4 && r[1].left == -3 && r[2].left == 0);
    if (r.size() >= 3) CHECK(near(r[0].frames, 84000, 30) && near(r[1].frames, 2 * 70000, 30));  // (one straight on after the other)
    CHECK(near(last, (84000 + 140000) / kTick, 3) && !s.playing(m) && s.list().empty() && s.time(m).length == 0);

    // another rate: as long as it says
    h = {};
    CHECK(s.play({c}, 127, 0, 1) != 0);
    CHECK(s.play({none}, 127, 0, 1) == 0 && s.play({d.d.size() + 4096}, 127, 0, 1) == 0 && s.play({d.d.size() - 8}, 127, 0, 1) == 0);
    g.run(150, &h);
    const std::vector<Heard::Run> t = h.runs(unit);
    CHECK(!t.empty() && near(t[0].frames, 1500 * 28 * 2, 60));
    CHECK(g.streams->list().empty());
}

void round_and_round(int unit) {
    Disc d;
    const std::uint64_t a = d.vag(700, 5), tiny = d.vag(0, 1);
    Game g(d);
    Heard h;
    const std::uint32_t m = g.streams->play({a, 0, true}, 127, 0, 1);
    int before = 0, wraps = 0;
    for (int i = 0; i < 300; ++i) {
        g.run(1, &h);
        const Streams::Time t = g.streams->time(m);
        CHECK(t.length == 700 * 28 * 1024 / 48000 && t.played >= 0 && t.played <= t.length);
        wraps += t.played < before, before = t.played;
    }
    const std::vector<Heard::Run> r = h.runs(unit);
    CHECK(g.streams->playing(m) && r.size() == 1 && r[0].left == 5 && r[0].frames > 299 * kTick);  // (no gap where it goes round)
    CHECK(wraps >= 5);
    g.streams->stop(m);
    h = {};
    g.run(10, &h);
    CHECK(!g.streams->playing(m) && h.runs(unit).back().left == 0);
    const std::uint32_t n = g.streams->play({tiny, 0, true}, 127, 0, 1);  // (an empty one that loops: it ends, it does not hang)
    g.run(60);
    CHECK(!g.streams->playing(n));
}

void two_sides(int unit) {
    Disc d;
    const std::uint64_t l = d.vag(1280, 6), r = d.vag(1280, -2), both = d.vag(1280, 3, 48000, -5);
    {
        Game g(d);
        Heard h;
        g.streams->play({l, r}, 127, 0, 1);
        g.run(60, &h);
        const auto x = h.runs(unit * 1);
        CHECK(!x.empty() && x[0].left == 6 && x[0].right == -2 && near(x[0].frames, 1280 * 28, 40));
        CHECK(g.streams->list().empty());
    }
    {
        Game g(d, rac::sound::kRac1Streams);
        Heard h;
        g.streams->play({both}, 127, 0, 1);
        g.run(60, &h);
        const auto x = h.runs(unit);
        CHECK(!x.empty() && x[0].left == 3 && x[0].right == -5 && near(x[0].frames, 1280 * 28, 40));
    }
}

void volumes(int unit) {
    Disc d;
    const std::uint64_t a = d.vag(20000, 6);
    Game g(d);
    Streams& s = *g.streams;
    const std::uint32_t m = s.play({a}, 127, 0, 1);
    const auto now = [&] {
        Heard h;
        g.run(3);
        g.run(1, &h);
        return h.all.back();
    };
    CHECK(near(now().left, unit * 6, 200));
    s.set_volume(m, 64);  // (by the square, as the console's)
    CHECK(near(now().left, unit * 6 / 4, 200));
    s.set_volume(m, 127), s.set_pan(m, 90);
    CHECK(now().left == 0 && now().right > unit * 6);
    s.set_pan(m, 270);
    CHECK(now().right == 0 && now().left > unit * 6);
    s.set_pan(m, -90);  // (the same place)
    CHECK(now().right == 0 && now().left > unit * 6);
    s.set_pan(m, 0);
    // paused, by itself and with its group: silent, and it goes on from where it was
    const std::int32_t before = s.time(m).played;
    s.pause(m, true);
    CHECK(now().left == 0 && s.list()[0].paused);
    g.run(120);
    CHECK(s.playing(m) && s.time(m).played == before);
    s.pause_groups(1u << 1, true), s.pause(m, false);
    CHECK(now().left == 0);
    s.pause_groups(1u << 2, false);
    CHECK(now().left == 0);
    s.pause_groups(1u << 1, false);
    CHECK(near(now().left, unit * 6, 200));
    // the player's volume for its group (the Options' music), 0 too
    g.player.SetMasterVolume(1, 0x200), s.group_volume(1u << 1);
    CHECK(near(now().left, unit * 6 / 4, 200));
    g.player.SetMasterVolume(1, 0), s.group_volume(1u << 1);
    CHECK(now().left == 0 && s.playing(m));
    g.player.SetMasterVolume(1, 0x400), s.group_volume(1u << 1);
    CHECK(near(now().left, unit * 6, 200));
    float l = 0, r = 0;
    s.gain(127, 0, 1, l, r);
    CHECK(l == r && l > 0.3f && l <= 1.0f);

    // four at once and no more; the handles of those gone answer nothing
    std::uint32_t h[3];
    for (std::uint32_t& x : h) x = s.play({a}, 0, 0, 2);
    CHECK(h[0] != 0 && h[2] != 0 && s.play({a}, 0, 0, 2) == 0);
    s.stop(h[1]);
    const std::uint32_t again = s.play({a}, 0, 0, 2);
    CHECK(again != 0 && again != h[1] && !s.playing(h[1]) && s.playing(again));
    s.stop(h[1]);
    CHECK(s.playing(again));
    s.stop_all();
    CHECK(s.list().empty() && now().left == 0);
}

// a disc slow by any amount sounds the same; one that cannot be read ends the stream and nothing more
void a_bad_disc(int unit) {
    Disc d;
    const std::uint64_t a = d.vag(6000, 4), b = d.vag(1000, 2), c = d.vag(3000, -6, 32000);
    const auto play = [&](int late) {
        Game g(d, rac::sound::kRac2Streams, late);
        Heard h;
        const std::uint32_t m = g.streams->play({a}, 100, 20, 1);
        g.streams->queue(m, {b});
        g.run(20, &h);
        g.streams->play({c, b, true}, 80, 300, 2);
        g.run(200, &h);
        return h.all;
    };
    const auto fast = play(0), slow = play(4000);
    CHECK(fast.size() == slow.size() && std::memcmp(fast.data(), slow.data(), fast.size() * sizeof fast[0]) == 0);

    Game g(d, rac::sound::kRac2Streams, 0, a + 60000);  // (torn off: whole pages of 32 KB)
    Heard h;
    const std::uint32_t m = g.streams->play({a}, 127, 0, 1);
    CHECK(m != 0);
    g.run(120, &h);
    CHECK(!g.streams->playing(m) && h.runs(unit)[0].left == 4 && h.runs(unit)[0].frames > 32000 / 16 * 28 / 2 && h.all.back().left == 0);
    CHECK(g.streams->play({c}, 127, 0, 1) == 0);

    Disc cut;  // a VAG that says it is longer than the file
    const std::uint64_t e = cut.vag(3000, 4);
    cut.d.resize(e + 0x30 + 1000 * 16 + 5);
    Game k(cut);
    h = {};
    const std::uint32_t n = k.streams->play({e, 0, true}, 127, 0, 1);
    k.run(120, &h);
    CHECK(!k.streams->playing(n) && near(h.runs(unit)[0].frames, 28000, 60));
}

// the driver's numbers, as a game's library sends them
void by_command(int unit) {
    Disc d;
    const std::uint64_t a = d.vag(5000, 4), b = d.vag(500, 1);
    Game g(d, rac::sound::kRac3Streams);
    const auto send = [&](std::uint32_t id, std::vector<std::uint32_t> w) {
        w.resize(8);
        std::int32_t r = -77;
        return g.streams->command(id, w.data(), r) ? r : -99;
    };
    CHECK(send(0x2a, {2, kBuffer}) == 1);
    const std::uint32_t at = static_cast<std::uint32_t>(a / 2048), next = static_cast<std::uint32_t>(b / 2048);
    const auto m = static_cast<std::uint32_t>(send(0x2c, {at, 0, 0x400u << 16, 0, 1, 0, 0}));
    CHECK(m >> 24 == 4 && send(0x4f, {m}) == 0 && send(0x4f, {m + 1}) == -1);  // (RAC3's: started from the next vsync on)
    Heard h;
    g.run(2, &h);
    CHECK(send(0x4f, {m}) == 1 && send(0x19, {m}) == static_cast<int>(m) && near(h.all.back().left, unit * 4, 200));
    CHECK(send(0x31, {m}) == 5000 * 28 / 48000 * 1024 + 5000 * 28 % 48000 * 1024 / 48000 && send(0x30, {m}) + send(0x32, {m}) == send(0x31, {m}) && send(0x30, {m}) > 0);
    CHECK(send(0x2c, {next, 0, 0x400u << 16, 0, 1, m, 0}) == 1);                      // (after it)
    CHECK(send(0x2c, {next, 0, 0x400u << 16, 0, 1, m + 1, 0x10}) == 0);               // (after one that is gone, or not at all)
    CHECK(send(0x2d, {m}) == 0 && g.streams->list()[0].paused && send(0x2e, {m}) == 0 && !g.streams->list()[0].paused);
    CHECK(send(0x13, {0x01000001}) == -99 && send(0x16, {2}) == -99 && g.streams->list()[0].paused && send(0x17, {2}) == -99);  // (the player's too)
    CHECK(send(0x21, {m, 3, 0x200, 0}) == static_cast<int>(m));
    h = {};
    g.run(3, &h);
    CHECK(near(h.all.back().left, unit, 200));
    CHECK(send(0x34, {}) == 0 && send(0x4f, {m}) == -1 && send(0x77, {}) == -99);
    // no VAG there: a stream all the same, silent, held while paused and then over (0 has a game ask again for ever)
    const auto none = static_cast<std::uint32_t>(send(0x2c, {at + 1, 0, 0x400u << 16, 0, 2, 0, 1}));
    CHECK(none >> 24 == 4 && send(0x30, {none}) == 0 && send(0x31, {none}) == 511 && send(0x32, {none}) == 511);
    h = {};
    g.run(5, &h);
    CHECK(send(0x4f, {none}) == 1 && send(0x19, {none}) == static_cast<int>(none) && send(0x2e, {none}) == 0);
    g.run(10, &h);
    CHECK(send(0x19, {none}) == static_cast<int>(none) && send(0x32, {none}) < 511 && send(0x32, {none}) > 0);
    g.run(30, &h);
    CHECK(send(0x19, {none}) == 0 && h.all.front().left == 0 && h.all.back().left == 0);
}
}  // namespace

int main() {
    const int unit = full_level(1);
    one_after_another(unit);
    round_and_round(unit);
    two_sides(unit);
    volumes(unit);
    a_bad_disc(unit);
    by_command(unit);
    std::printf("music: %s\n", g_failed == 0 ? "ok" : "FAILED");
    return g_failed != 0;
}
