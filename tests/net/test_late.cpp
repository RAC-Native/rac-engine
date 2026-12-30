// Going on without a guest that is late (LockstepConfig::wait_us, docs/online.md 9.35): the records made for it (pad_late.h) and
// the stream. The host plays at its own rate and a guest that fell behind catches up, several ticks a frame; the network of one
// guest breaks for a while. Every machine must play the same records at every tick, no press may count twice, the host must not
// stop for more than the time it was given, and with the option off, or for a guest that cannot catch up, all is as before. Far away
// guests (a round trip longer than the lead) play along without being waited for, and nobody is kept for ever.
#include <rac/net/lockstep.h>
#include <rac/net/pad_late.h>

#include <algorithm>
#include <cstring>
#include <memory>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;

struct Random {
    uint64_t s;
    uint32_t next() {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<uint32_t>(s >> 33);
    }
    uint32_t below(uint32_t n) { return next() % n; }
};

PadRecord pad(uint16_t buttons, uint8_t stick = 0, uint8_t flags = kPadRecordPresent) {
    PadRecord r;
    r.buttons[0] = static_cast<uint8_t>(buttons);
    r.buttons[1] = static_cast<uint8_t>(buttons >> 8);
    r.sticks[2] = stick;
    r.flags = flags;
    return r;
}
uint16_t down(const PadRecord& r) { return static_cast<uint16_t>(r.buttons[0] | r.buttons[1] << 8); }

// a PadLate fed records, and what it gave
struct Given {
    PadLate p;
    std::vector<PadRecord> out;
    void in_time(const PadRecord& r) {
        uint8_t b[kPadRecordSize];
        pad_record_encode(r, b);
        p.in_time(b);
        out.push_back(pad_record_decode(b));
    }
    void too_late(const PadRecord& r) {
        uint8_t b[kPadRecordSize];
        pad_record_encode(r, b);
        p.too_late(b);
    }
    void stand_in(int n = 1) {
        for (int i = 0; i < n; ++i) {
            uint8_t b[kPadRecordSize];
            p.stand_in(b);
            out.push_back(pad_record_decode(b));
        }
    }
    int presses(uint16_t button) const {
        int n = 0;
        uint16_t was = 0;
        for (const PadRecord& r : out) {
            n += (down(r) & ~was & button) != 0;
            was = down(r);
        }
        return n;
    }
};

void test_pad() {
    {  // never late: every record unchanged, whatever it holds
        Random rnd{5};
        PadLate p;
        bool same = true;
        for (int i = 0; i < 5000; ++i) {
            uint8_t a[kPadRecordSize], b[kPadRecordSize];
            for (uint8_t& x : a) x = static_cast<uint8_t>(rnd.next());
            std::memcpy(b, a, sizeof a);
            p.in_time(b);
            same = same && std::memcmp(a, b, sizeof a) == 0;
        }
        CHECK(same);
    }
    {  // the direction and a button held for long: a quarter of a second, then the pad let go; still held when its records come again: no second press
        Given g;
        for (int i = 0; i < 30; ++i) g.in_time(pad(0x20, 100));
        g.stand_in(60);
        for (int i = 30; i < 90; ++i) CHECK(down(g.out[static_cast<size_t>(i)]) == (i < 45 ? 0x20 : 0) && g.out[static_cast<size_t>(i)].sticks[2] == (i < 45 ? 100 : 0));
        CHECK(g.out.back().flags == kPadRecordPresent);
        for (int i = 0; i < 10; ++i) g.too_late(pad(0x20, 100));
        g.stand_in();
        CHECK(down(g.out.back()) == 0 && g.out.back().sticks[2] == 100);
        for (int i = 0; i < 10; ++i) g.in_time(pad(0x20, 100));
        CHECK(down(g.out.back()) == 0 && g.presses(0x20) == 1);
        g.in_time(pad(0));
        g.in_time(pad(0x20));
        CHECK(down(g.out.back()) == 0x20 && g.presses(0x20) == 2);
    }
    {  // a press just made: let go as a tap would be, given once
        Given g;
        g.in_time(pad(0));
        g.in_time(pad(0x40, 50));
        g.stand_in(40);
        CHECK(g.presses(0x40) == 1);
        int n = 0;
        for (const PadRecord& r : g.out) n += (down(r) & 0x40) != 0;
        CHECK(n == static_cast<int>(PadLate::kTapTicks));
        for (int i = 0; i < 5; ++i) g.too_late(pad(0x40));
        for (int i = 0; i < 5; ++i) g.in_time(pad(0x40));
        CHECK(g.presses(0x40) == 1 && down(g.out.back()) == 0);
    }
    {  // a tap made while late: pressed once at the next tick, up at the one after
        Given g;
        for (int i = 0; i < 5; ++i) g.in_time(pad(0));
        g.stand_in(12);
        for (int i = 0; i < 3; ++i) g.too_late(pad(0));
        for (int i = 0; i < 5; ++i) g.too_late(pad(0x40, 7));
        for (int i = 0; i < 3; ++i) g.too_late(pad(0, 9));
        g.stand_in(5);
        CHECK(g.presses(0x40) == 1);
        const size_t at = g.out.size() - 5;
        CHECK(down(g.out[at]) == 0x40 && down(g.out[at + 1]) == 0 && g.out[at].sticks[2] == 9);
    }
    {  // one made long before the newest record: forgotten
        Given g;
        g.in_time(pad(0));
        g.stand_in(60);
        for (int i = 0; i < 5; ++i) g.too_late(pad(0x40));
        for (int i = 0; i < 40; ++i) g.too_late(pad(0));
        g.stand_in(5);
        CHECK(g.presses(0x40) == 0);
    }
    {  // released and pressed again while the stream still held it: let go for a tick, then the second press
        Given g;
        for (int i = 0; i < 20; ++i) g.in_time(pad(0x10));
        g.stand_in(6);
        g.too_late(pad(0x10));
        g.too_late(pad(0));
        g.too_late(pad(0x10));
        g.stand_in(3);
        const size_t at = g.out.size() - 3;
        CHECK(down(g.out[at]) == 0 && down(g.out[at + 1]) == 0x10 && down(g.out[at + 2]) == 0x10 && g.presses(0x10) == 2);
    }
    {  // the next item and the mouse's movement: carried to the next tick, once
        Given g;
        g.in_time(pad(0));
        g.stand_in(4);
        PadRecord r = pad(0);
        r.look[0] = 100;
        r.look[3] = -7;
        g.too_late(r);
        r.flags |= kPadRecordNext | 0x14;  // (0x14: a game's own bits)
        g.too_late(r);
        g.stand_in(2);
        const PadRecord& a = g.out[g.out.size() - 2];
        CHECK(a.flags == (kPadRecordPresent | kPadRecordNext | 0x14) && a.look[0] == 200 && a.look[3] == -14);
        CHECK(g.out.back().flags == kPadRecordPresent && g.out.back().look[0] == 0);
    }
    {  // two of them, and one given again before the next: each once, whatever their age
        Given g;
        g.in_time(pad(0));
        g.stand_in(30);
        for (int i = 0; i < 60; ++i) g.too_late(pad(0, 0, static_cast<uint8_t>(kPadRecordPresent | (i == 3 ? 0x14 : i == 4 ? 0x20 : i == 6 || i == 7 ? 0x14 : 0))));
        g.stand_in(6);
        const size_t at = g.out.size() - 6;
        const uint8_t want[6] = {0x14, 0x20, 0x14, 0, 0, 0};
        for (size_t i = 0; i < 6; ++i) CHECK(g.out[at + i].flags == (kPadRecordPresent | want[i]));
    }
    {  // nobody there yet: zeros
        Given g;
        g.stand_in(3);
        uint8_t b[kPadRecordSize];
        pad_record_encode(g.out.back(), b);
        CHECK(std::all_of(b, b + kPadRecordSize, [](uint8_t x) { return x == 0; }));
    }
    // at random: at no moment has the stream more presses of a button than the player made
    for (uint64_t seed = 1; seed <= 200; ++seed) {
        Random rnd{seed};
        Given g;
        uint16_t held = 0, was_in = 0, was_out = 0;
        int in[16] = {}, out[16] = {};
        size_t seen = 0;
        bool ok = true;
        std::vector<PadRecord> waiting;  // the player's records not here yet
        auto made = [&](const PadRecord& r) {
            for (int b = 0; b < 16; ++b) in[b] += (down(r) & ~was_in) >> b & 1;
            was_in = down(r);
        };
        bool broken = false;
        for (int t = 0; t < 2000; ++t) {
            if (rnd.below(40) == 0) broken = !broken;
            if (rnd.below(4) == 0) held ^= static_cast<uint16_t>(1u << rnd.below(16));
            waiting.push_back(pad(held));
            if (broken) {
                g.stand_in();
            } else {
                for (size_t i = 0; i + 1 < waiting.size(); ++i) {
                    made(waiting[i]);
                    g.too_late(waiting[i]);
                }
                made(waiting.back());
                g.in_time(waiting.back());
                waiting.clear();
            }
            for (; seen < g.out.size(); ++seen) {
                for (int b = 0; b < 16; ++b) out[b] += (down(g.out[seen]) & ~was_out) >> b & 1;
                was_out = down(g.out[seen]);
            }
            for (int b = 0; b < 16; ++b) ok = ok && out[b] <= in[b];
        }
        CHECK(ok);
    }
}

// a player far away: every record too late, by a time that changes: some ticks get none, some two or three. What the player holds stays
// held, each press is there once, and the mouse moves as far as it did
void test_pad_far() {
    for (uint64_t seed = 1; seed <= 200; ++seed) {
        Random rnd{seed};
        Given g;
        std::vector<PadRecord> made;
        size_t given = 0;
        std::vector<int> in, out;  // (each press: how many ticks)
        int64_t look_in = 0, look_out = 0;
        bool on = false;
        int left = 20;
        for (int t = 0; t < 3000; ++t) {
            if (--left == 0) {  // (a tap of 5 ticks or more, or something held for up to a second)
                on = !on;
                if (on) in.push_back(0);
                left = on ? 5 + static_cast<int>(rnd.below(rnd.below(2) == 0 ? 6 : 60)) : 6 + static_cast<int>(rnd.below(40));
            }
            if (on) ++in.back();
            PadRecord r = pad(on ? 0x40 : 0, static_cast<uint8_t>(t / 100));
            r.look[0] = static_cast<int16_t>(static_cast<int>(rnd.below(200)) - 100);
            look_in += t < 2980 ? r.look[0] : 0;
            if (t >= 2980) r.look[0] = 0;
            made.push_back(r);
            const size_t behind = 3 + rnd.below(4);  // (3 to 6 ticks on the way)
            for (; given + behind < made.size(); ++given) g.too_late(made[given]);
            g.stand_in();
        }
        for (; given < made.size(); ++given) g.too_late(made[given]);
        g.stand_in(6);
        bool was = false;
        for (const PadRecord& r : g.out) {
            const bool is = (down(r) & 0x40) != 0;
            if (is && !was) out.push_back(0);
            if (is) ++out.back();
            was = is;
            look_out += r.look[0];
        }
        CHECK(in.size() == out.size() && in.size() > 40 && look_in == look_out);
        for (size_t i = 0; i + 1 < std::min(in.size(), out.size()); ++i) CHECK(out[i] >= in[i] - 3 && out[i] <= in[i] + 3);
    }
}

// --- the stream ---

SessionConfig config(const char* name, uint64_t seed, bool drop_in = false) {
    SessionConfig c;
    c.endpoint.hello.game_id = 4;
    c.endpoint.hello.build = "late-test";
    c.endpoint.hello.capabilities = {{kCapabilityLockstep, 1, true}, {"sim:toy-1", 1, true}};
    c.endpoint.seed = seed;
    c.local_names = {name};
    c.drop_in = drop_in;
    c.max_players = 4;
    return c;
}

struct Machine {
    std::unique_ptr<Session> session;
    PadLateRecords late;
    std::unique_ptr<Lockstep> ls;
    std::vector<std::vector<uint8_t>> played;  // each tick's records
    int catch_up = 4;    // ticks a frame at most when it is behind, or with `slowly` one more every so many frames
    uint64_t slowly = 0;
    bool frozen = false;  // the whole machine stops (a frame that lasts)
    bool covered = false;  // the network goes on (a thread keeps it alive), the game does not: its window is covered
    uint64_t rests = 0;    // a slow machine: one frame in so many it does nothing at all (0: none)
    int presses = 0;      // the player's own, of button 0
    bool was = false;
    uint64_t frames = 0, stops = 0, stop = 0, longest = 0;  // frames without a tick
    uint32_t most_behind = 0;
    Reason why = Reason::kNone;  // its session's end
};

struct World {
    LoopbackNetwork net;
    uint64_t now = 1'000'000;
    std::vector<Machine> m;
    uint64_t wait_us = 0;
    uint32_t max_lead = 0;
    uint64_t frame_no = 0;
    size_t places = 0;  // (the stream's slots, more than 4)
    bool quiet = false;  // (nobody presses anything)
    bool items = false;  // (the next item, asked for in one tick of every 90)
    explicit World(uint64_t seed) : net(seed) {}

    LockstepConfig lockstep(Machine& x) {
        LockstepConfig c{kPadRecordSize, 3, 60};
        c.max_lead = max_lead;
        c.send_at_once = true;
        c.capacity = 4;
        if (places != 0) c.capacity = places;
        c.wait_us = wait_us;
        c.late = &x.late;
        return c;
    }
    Address host() { return m[0].session->endpoint().transport().local_address(); }
    void sessions(int n) {
        for (int i = 0; i < n; ++i) {
            now += kStep;
            net.set_time(now);
            for (auto& x : m) {
                x.session->update(now);
                SessionEvent e;
                while (x.session->poll(e)) {
                }
            }
        }
    }
    void start(bool drop_in = false) {
        m.reserve(4);  // (each Lockstep points to its machine's PadLateRecords)
        m.resize(3);
        m[0].session = Session::host(net.create(), config("H", 1, drop_in));
        m[1].session = Session::join(net.create(), config("A", 2, drop_in), host(), now);
        m[2].session = Session::join(net.create(), config("B", 3, drop_in), host(), now);
        sessions(40);
        for (auto& x : m) x.session->set_ready(true);
        sessions(40);
        CHECK(m[0].session->start(7));
        sessions(40);
        for (auto& x : m) {
            x.ls = std::make_unique<Lockstep>(*x.session, lockstep(x));
            CHECK(x.ls->valid());
        }
        net.set_conditions({3'000, 2'000, 0, 0});
    }
    // the player's pad now, by the wall's clock: a tap of 6 frames every 40 or so, a direction that turns
    PadRecord pad_now(size_t who) const {
        const uint64_t f = frame_no + who * 13;
        if (quiet) return pad(0);
        if (items) return pad(0, 0, static_cast<uint8_t>(kPadRecordPresent | (f % 90 == 0 ? kPadRecordNext : 0)));
        return pad(static_cast<uint16_t>(f % 41 < 6 ? 1 : 0) | static_cast<uint16_t>(f % 200 < 90 ? 0x20 : 0), static_cast<uint8_t>(f / 50));
    }
    void frame() {
        now += kStep;
        ++frame_no;
        net.set_time(now);
        for (size_t i = 0; i < m.size(); ++i) {
            Machine& x = m[i];
            if (!x.ls || x.frozen || (x.rests != 0 && frame_no % x.rests == 0)) continue;
            ++x.frames;
            x.ls->update(now);
            SessionEvent e;
            while (x.ls->poll(e))
                if (e.kind == SessionEvent::Kind::kEnded) x.why = e.reason;
            if (x.covered) continue;
            const PadRecord p = pad_now(i);
            const bool on = (down(p) & 1) != 0;
            x.presses += on && !x.was;
            x.was = on;
            x.most_behind = std::max(x.most_behind, x.ls->behind());
            int n = 0;
            const int fast = x.slowly != 0 ? 1 + (frame_no % x.slowly == 0) : x.catch_up;
            for (; n < (x.ls->behind() != 0 ? fast : 1); ++n) {
                while (x.ls->needs_input()) {
                    uint8_t b[kPadRecordSize];
                    pad_record_encode(p, b);
                    CHECK(x.ls->submit(b));
                }
                std::vector<uint8_t> all;
                if (!x.ls->advance(all)) break;
                const uint32_t t = x.ls->tick() - 1;
                if (x.ls->checksum_due(t)) {
                    uint64_t h = t;
                    for (uint8_t v : all) h = (h ^ v) * 1099511628211ull;
                    x.ls->report_checksum(t, h);
                }
                x.played.push_back(std::move(all));
            }
            if (n == 0) {
                ++x.stops;
                x.longest = std::max(x.longest, ++x.stop);
            } else {
                x.stop = 0;
            }
        }
    }
    void frames(int n) {
        for (int i = 0; i < n; ++i) frame();
    }
    void cut(size_t who, bool on) { net.cut(host(), m[who].session->endpoint().transport().local_address(), on); }
    uint8_t member(size_t who) { return m[who].session->member(); }
    void allow() {
        for (size_t i = 1; i < m.size(); ++i) m[0].ls->may_go_on_without(member(i), true);
    }
    // (one way: half of it, and up to 2 ms more)
    void round_trip(uint64_t ms, double loss = 0) { net.set_conditions({ms * 500, 2'000, loss, 0}); }
    int lag(size_t who) const { return static_cast<int>(m[0].ls->tick() - m[who].ls->tick()); }  // (ticks its simulation is behind the host's)
    int until_back(size_t who, int most = 3600) {
        int n = 0;
        for (; n < most && (n < 3 || m[0].ls->gone_on_without(member(who)) || m[who].ls->behind() > 2); ++n) frame();
        return n;
    }
    void clear() {
        for (auto& x : m) x.frames = x.stops = x.stop = x.longest = 0, x.most_behind = 0;
    }
    // the same records at every tick on every machine, up to the shortest history
    bool same() const {
        size_t n = SIZE_MAX;
        for (auto& x : m) n = std::min(n, x.played.size());
        for (size_t t = 0; t < n; ++t)
            for (auto& x : m)
                if (x.played[t] != m[0].played[t]) return false;
        return n > 0;
    }
    int presses(size_t who, uint8_t button) const {  // in the stream, of player `who`'s slot
        int n = 0;
        bool was = false;
        for (const auto& r : m[0].played) {
            const bool on = (r[who * kPadRecordSize] & button) != 0;
            n += on && !was;
            was = on;
        }
        return n;
    }
};

uint64_t ms(uint64_t frames) { return frames * kStep / 1000; }

// one guest silent for `gap` frames: the others go on after the wait, it catches up, nothing is made up after that
void test_silence(uint64_t seed, int gap, bool freeze) {
    World w(seed);
    w.wait_us = 100'000;
    w.max_lead = 9;
    w.start();
    w.allow();
    w.frames(600);
    CHECK(w.same() && w.m[0].ls->stats().stood_in == 0 && w.m[0].ls->stats().gone_on == 0);
    w.clear();
    const auto part = [&](bool on) {
        if (freeze) w.m[1].frozen = on;
        else w.cut(1, on);
    };
    part(true);
    w.frames(gap);
    const bool without = w.m[0].ls->gone_on_without(w.member(1));
    CHECK(without == (gap > 9) && !w.m[0].ls->gone_on_without(w.member(2)));
    part(false);
    int back = 0;
    for (; back < 600 && (back < 3 || w.m[0].ls->gone_on_without(w.member(1)) || w.m[1].ls->behind() != 0); ++back) w.frame();
    const uint64_t made = w.m[0].ls->stats().stood_in;
    w.frames(600);
    CHECK(w.m[0].ls->stats().stood_in == made);
    CHECK(w.m[0].ls->stats().gone_on == (gap > 8 ? 1u : 0u));
    CHECK(w.same());
    CHECK(w.m[0].longest <= 8);  // (the 0.1 s it was given, and the records on their way)
    CHECK(w.m[2].longest <= 9);
    // of the presses the player made, none twice; lost: those of the time nobody heard it, but for the last quarter of a second
    const int in = w.m[1].presses, out = w.presses(1, 1);
    CHECK(out <= in && out >= in - gap / 41 - 1);
    CHECK(w.presses(2, 1) >= w.m[2].presses - 1 && w.presses(2, 1) <= w.m[2].presses);
    std::fprintf(stderr, "late: %llu ms of %s: the host stopped for %llu ms at most, %llu ticks made up; back in step after %llu ms, %u ticks behind at most; %d presses of %d\n",
                 static_cast<unsigned long long>(ms(static_cast<uint64_t>(gap))), freeze ? "a stopped machine" : "silence", static_cast<unsigned long long>(ms(w.m[0].longest)),
                 static_cast<unsigned long long>(made), static_cast<unsigned long long>(ms(static_cast<uint64_t>(back))), w.m[1].most_behind, out, in);
}

// as before: the option off, a guest the game did not name, the ticks that wait for all
void test_waits() {
    for (int k = 0; k < 3; ++k) {
        World w(7);
        w.wait_us = k == 0 ? 0 : 100'000;
        w.start();
        if (k == 0 || k == 2) w.allow();
        w.frames(300);
        if (k == 1) w.m[0].ls->may_go_on_without(w.member(2), true);
        w.clear();
        if (k == 2) w.m[0].ls->wait_for_all(w.m[0].ls->tick() + 100);
        w.cut(1, true);
        w.frames(60);
        w.cut(1, false);
        w.frames(300);
        CHECK(w.m[0].longest >= 50);
        CHECK(w.m[0].ls->stats().stood_in == 0 && w.m[0].ls->stats().gone_on == 0);
        CHECK(w.m[1].most_behind == 0 && w.m[2].most_behind == 0);  // (nobody goes on without anybody: nothing for the guests to do)
        CHECK(w.same());
        if (k == 0) continue;
        const size_t who = k == 1 ? 2 : 1;  // (the guest it named; the time for all over: it goes on)
        w.clear();
        w.cut(who, true);
        w.frames(60);
        w.cut(who, false);
        w.frames(300);
        CHECK(w.m[0].ls->stats().gone_on == 1 && w.m[0].longest <= 8 && w.m[who].most_behind != 0 && w.same());
    }
}

// a poor wifi: 110 to 180 ms of silence every half second, for a minute: never worse than waiting
void test_short_gaps(uint64_t seed) {
    uint64_t stops[2] = {}, longest[2] = {};
    int in[2] = {}, out[2] = {};
    for (int k = 0; k < 2; ++k) {
        World w(seed);
        w.wait_us = k == 0 ? 0 : 100'000;
        w.max_lead = 9;
        w.start();
        w.allow();
        w.frames(300);
        w.clear();
        Random rnd{seed};
        for (int i = 0; i < 120; ++i) {
            w.cut(1, true);
            w.frames(7 + static_cast<int>(rnd.below(5)));
            w.cut(1, false);
            w.frames(18 + static_cast<int>(rnd.below(10)));
        }
        w.frames(300);
        CHECK(w.same());
        stops[k] = w.m[0].stops;
        longest[k] = w.m[0].longest;
        in[k] = w.m[1].presses;
        out[k] = w.presses(1, 1);
        CHECK(out[k] <= in[k]);
        if (k == 1)
            std::fprintf(stderr, "late: 120 gaps of 117 to 183 ms: the host stopped for %llu ms in all when it waits, %llu when it goes on (at most %llu and %llu at a time); presses %d of %d and %d of %d; %llu ticks made up\n",
                         static_cast<unsigned long long>(ms(stops[0])), static_cast<unsigned long long>(ms(stops[1])), static_cast<unsigned long long>(ms(longest[0])),
                         static_cast<unsigned long long>(ms(longest[1])), out[0], in[0], out[1], in[1], static_cast<unsigned long long>(w.m[0].ls->stats().stood_in));
    }
    CHECK(stops[1] <= stops[0] && longest[1] <= longest[0]);
    CHECK(out[1] >= in[1] - 2);
}

// both guests on a bad network, each cut off or stopped now and then, at times together
void test_random(uint64_t seed) {
    World w(seed);
    w.wait_us = 100'000;
    w.max_lead = seed % 2 != 0 ? 9 : 0;
    w.start();
    w.allow();
    w.net.set_conditions({15'000, 15'000, 0.08, 0.03});
    w.frames(300);
    Random rnd{seed};
    int left[3] = {};
    bool cut[3] = {};
    for (int f = 0; f < 12000; ++f) {
        for (size_t i = 1; i < 3; ++i) {
            if (left[i] != 0 && --left[i] == 0) {
                w.cut(i, false);
                w.m[i].frozen = false;
            } else if (left[i] == 0 && rnd.below(150) == 0) {
                left[i] = 1 + static_cast<int>(rnd.below(rnd.below(4) == 0 ? 200 : 20));
                cut[i] = rnd.below(2) == 0;
                if (cut[i]) w.cut(i, true);
                else w.m[i].frozen = true;
            }
        }
        w.frame();
    }
    for (size_t i = 1; i < 3; ++i) {
        w.cut(i, false);
        w.m[i].frozen = false;
    }
    w.net.set_conditions({3'000, 2'000, 0, 0});
    w.frames(900);
    CHECK(w.same());
    CHECK(w.m[0].session->roster().players.size() == 3);
    uint32_t dt;
    uint8_t dm;
    for (auto& x : w.m) CHECK(!x.ls->poll_desync(dt, dm));
    for (size_t i = 1; i < 3; ++i) CHECK(w.presses(i, 1) <= w.m[i].presses && w.presses(i, 1) >= w.m[i].presses * 8 / 10);
    for (size_t i = 1; i < 3; ++i) CHECK(!w.m[0].ls->gone_on_without(w.member(i)) && w.m[i].ls->behind() == 0);
    CHECK(w.m[0].ls->stats().gone_on > 20 && w.m[0].played.size() > (w.max_lead != 0 ? 12500u : 9500u));  // (without the lead that follows the network, 9.31, the short waits stay)
    std::fprintf(stderr, "late: at random, seed %llu: gone on %llu times, %llu ticks made up, %zu ticks in 13200 frames, the longest stop %llu ms; presses %d of %d and %d of %d\n",
                 static_cast<unsigned long long>(seed), static_cast<unsigned long long>(w.m[0].ls->stats().gone_on), static_cast<unsigned long long>(w.m[0].ls->stats().stood_in),
                 w.m[0].played.size(), static_cast<unsigned long long>(ms(w.m[0].longest)), w.presses(1, 1), w.m[1].presses, w.presses(2, 1), w.m[2].presses);
}

// a guest that says it can catch up and cannot: after 5 s it is waited for, once, and the play goes on in step
void test_cannot_catch_up() {
    World w(9);
    w.wait_us = 100'000;
    w.start();
    w.allow();
    w.m[1].catch_up = 1;
    w.frames(300);
    w.clear();
    w.cut(1, true);
    w.frames(60);
    w.cut(1, false);
    w.frames(270);
    CHECK(w.m[0].ls->gone_on_without(w.member(1)) && w.m[0].longest <= 8);
    w.frames(120);
    CHECK(!w.m[0].ls->gone_on_without(w.member(1)));
    CHECK(w.m[0].longest >= 40 && w.m[0].longest <= 64);
    const uint64_t made = w.m[0].ls->stats().stood_in;
    w.frames(600);
    CHECK(w.m[0].ls->stats().stood_in == made && w.m[1].ls->behind() <= 4 && w.same());
}

// the host's own line stops a moment before it would wait once for such a guest: nobody is heard for some seconds, and the other guest is one the host
// always waits for (an older build), so the wait begins and nothing moves. The first is silent, not too slow: it stays, and is waited for again
void test_silent_while_waited_for() {
    const auto play = [](World& w, int most) {  // (it is away for a second, and 60 ticks behind from then on)
        w.wait_us = 100'000;
        w.start();
        w.m[0].ls->may_go_on_without(w.member(1), true);
        w.m[1].catch_up = 1;
        w.frames(300);
        w.cut(1, true);
        w.frames(60);
        w.cut(1, false);
        int n = 0;
        for (; n < most && w.m[0].ls->gone_on_without(w.member(1)); ++n) w.frame();
        return n;
    };
    World first(9);
    const int at = play(first, 600);
    CHECK(at > 270 && at < 390);  // (when it is waited for)
    for (int before : {5, 15, 25})
        for (int gap : {60, 120, 230}) {
            World w(9);
            CHECK(play(w, at - before) == at - before);
            w.cut(1, true);
            w.cut(2, true);
            w.frames(gap);
            w.cut(1, false);
            w.cut(2, false);
            w.frames(900);
            CHECK(w.m[0].ls->stats().left_behind == 0 && w.m[0].session->roster().players.size() == 3);
            CHECK(!w.m[0].ls->gone_on_without(w.member(1)) && w.lag(1) < 9 && w.lag(2) < 9 && w.same());
        }
}

// one that gains only 12 ticks a second: it takes 14 s to make up for 3 s, and nobody waits for it meanwhile
void test_slow_catch_up() {
    World w(10);
    w.wait_us = 100'000;
    w.start();
    w.allow();
    w.m[1].slowly = 5;
    w.frames(300);
    w.clear();
    w.cut(1, true);
    w.frames(180);
    w.cut(1, false);
    int back = 0;
    for (; back < 1800 && (back < 3 || w.m[0].ls->gone_on_without(w.member(1)) || w.m[1].ls->behind() != 0); ++back) w.frame();
    std::fprintf(stderr, "late: 12 ticks a second gained: back in step after %llu ms, the host stopped for %llu ms at most\n", static_cast<unsigned long long>(ms(static_cast<uint64_t>(back))),
                 static_cast<unsigned long long>(ms(w.m[0].longest)));
    CHECK(back > 600 && back < 1200 && w.m[0].longest <= 8);
    w.frames(300);
    CHECK(w.same() && w.m[0].longest <= 8 && w.m[0].ls->stats().gone_on == 1);
}

// a round trip longer than the lead may ever be (6 ticks: 100 ms), the whole session long, and a silence in it. Nobody waits for such a guest: the
// host plays 60 ticks a second and the guest follows it by the time the network takes, and is there again soon after a silence. A stream of 8 players
// has 8 ticks to a message, one of 4 has 16: fewer than are played in a round trip
void test_far(size_t places, uint64_t trip, int gap, double loss = 0) {
    World w(static_cast<uint64_t>(gap) + trip + places);
    w.wait_us = 100'000;
    w.max_lead = 6;
    w.places = places;
    w.start();
    w.allow();
    w.round_trip(trip, loss);
    w.frames(600);  // (the first ticks wait for everybody)
    w.quiet = true;
    w.frames(60);
    const int in[3] = {0, w.m[1].presses, w.m[2].presses}, out[3] = {0, w.presses(1, 1), w.presses(2, 1)};
    w.quiet = false;
    w.frames(300);
    const int way = static_cast<int>(trip * 60 / 2000);  // (ticks played while a message is on its way)
    CHECK(!w.m[0].ls->gone_on_without(w.member(1)) && w.lag(1) <= way + 10 && w.lag(2) <= way + 10);
    w.clear();
    const size_t at = w.m[0].played.size();
    if (gap != 0) {
        w.cut(1, true);
        w.frames(gap);
        CHECK(w.m[0].ls->gone_on_without(w.member(1)));
        w.cut(1, false);
        w.frames(way * 2 + 3);
        CHECK(static_cast<int>(w.m[1].most_behind) >= gap - 12);  // (it knows how far behind it is, not only what has come)
    }
    const int back = w.until_back(1);
    const uint64_t longest = w.m[0].longest;
    w.frames(1800);
    const size_t ticks = w.m[0].played.size() - at;
    const int frames = gap + (gap != 0 ? way * 2 + 3 : 0) + back + 1800;
    std::fprintf(stderr, "late: %zu places, a round trip of %llu ms%s, silent for %llu ms: there again after %llu ms, then %d ticks behind; the host stopped for %llu ms at most and played %zu ticks in %d frames\n",
                 places, static_cast<unsigned long long>(trip), loss != 0 ? ", 3% lost" : "", static_cast<unsigned long long>(ms(static_cast<uint64_t>(gap))), static_cast<unsigned long long>(ms(static_cast<uint64_t>(back))),
                 w.lag(1), static_cast<unsigned long long>(ms(w.m[0].longest)), ticks, frames);
    CHECK(back <= way * 2 + gap / 2 + 30);
    CHECK(longest <= 8 && w.m[0].longest <= 8);
    CHECK(ticks * 100 >= static_cast<size_t>(frames) * 97);
    CHECK(w.lag(1) <= way + 10 && w.lag(2) <= way + 10);
    CHECK(w.same() && w.m[0].session->roster().players.size() == 3 && w.m[0].ls->stats().left_behind == 0);
    // (every press once, but for those of the silence)
    w.quiet = true;
    w.frames(120);
    for (size_t i = 1; i < 3; ++i) {
        const int made = w.m[i].presses - in[i], given = w.presses(i, 1) - out[i];
        CHECK(made > 40 && given <= made && given >= made - (i == 1 && gap != 0 ? gap / 41 + 1 : 0));
    }
}

// what a player does in one tick only, from far away and with messages lost: each record goes in some messages more
void test_far_and_lossy() {
    World w(91);
    w.wait_us = 100'000;
    w.max_lead = 6;
    w.start();
    w.allow();
    w.round_trip(200, 0.05);
    w.quiet = true;
    w.frames(900);
    w.quiet = false;
    w.items = true;
    const size_t at = w.m[0].played.size();
    w.frames(90 * 100);
    w.quiet = true;
    w.frames(60);
    for (size_t i = 1; i < 3; ++i) {
        int given = 0;
        for (size_t t = at; t < w.m[0].played.size(); ++t) given += (pad_record_decode(w.m[0].played[t].data() + i * kPadRecordSize).flags & kPadRecordNext) != 0;
        std::fprintf(stderr, "late: a round trip of 200 ms, 5%% lost: %d items of 100\n", given);
        CHECK(given == 100);
    }
    CHECK(w.same());
}

// the round trip grows and shrinks: in step while it fits the lead, else far, and in step again; and the lead alone, when the game lets it be long enough
void test_far_and_near() {
    for (uint32_t most : {0u, 6u, 30u}) {
        World w(17 + most);
        w.wait_us = 100'000;
        w.max_lead = most;
        w.start();
        w.allow();
        w.frames(600);
        CHECK(w.m[0].ls->stats().stood_in == 0);
        w.round_trip(250);
        w.frames(1800);
        w.clear();
        const uint64_t made = w.m[0].ls->stats().stood_in;
        w.frames(600);
        CHECK(w.m[0].longest <= 1 && w.m[0].stops <= 6);
        CHECK(most == 30 ? w.m[0].ls->stats().stood_in - made < 20 : w.m[0].ls->stats().stood_in - made > 1100);
        w.net.set_conditions({3'000, 2'000, 0, 0});
        w.frames(300);
        w.clear();
        const uint64_t again = w.m[0].ls->stats().stood_in;
        w.frames(600);
        CHECK(w.m[0].ls->stats().stood_in == again && w.m[0].stops == 0 && w.same());
    }
}

// its window is covered: the network answers, the game is not played. It comes back after some seconds and catches up; after ten it leaves, told why, and
// the others never stopped. So does one that does not acknowledge what it gets
void test_covered() {
    for (int secs : {5, 9, 15, 600}) {
        World w(static_cast<uint64_t>(secs));
        w.wait_us = 100'000;
        w.max_lead = 6;
        w.start();
        w.allow();
        w.round_trip(40);
        w.frames(600);
        w.clear();
        w.m[1].covered = true;
        w.frames(secs * 60);
        CHECK(w.m[0].longest <= 8);
        w.m[1].covered = false;
        const int back = w.until_back(1);
        w.frames(300);
        const bool stays = secs < 10;
        CHECK(w.m[0].session->roster().players.size() == (stays ? 3u : 2u) && w.m[1].session->ended() == !stays && w.m[0].longest <= 8);
        CHECK(w.m[0].ls->stats().left_behind == (stays ? 0u : 1u));
        CHECK(back < (stays ? secs * 25 : 4));
        CHECK(pad_record_present(w.m[0].played.back().data() + kPadRecordSize) == stays && w.same());
        if (stays) continue;
        SessionEvent e;
        bool told = false;
        while (w.m[1].ls->poll(e)) told = told || (e.kind == SessionEvent::Kind::kEnded && e.reason == Reason::kLeftBehind);
        CHECK(told || w.m[1].why == Reason::kLeftBehind);
        CHECK(w.m[1].ls->behind() == 0);
        // (not kept out: it may join again)
        CHECK(w.m[0].session->roster().players.size() == 2);
    }
}

// a machine that plays one tick a frame and no more: 2 s behind it is waited for, 6 s behind it leaves
void test_too_far_for_its_machine() {
    for (int gap : {120, 270}) {
        World w(static_cast<uint64_t>(gap));
        w.wait_us = 100'000;
        w.start();
        w.allow();
        w.m[1].catch_up = 1;
        w.frames(300);
        w.clear();
        w.cut(1, true);
        w.frames(gap);
        w.cut(1, false);
        w.frames(900);
        const bool stays = gap == 120;
        CHECK(w.m[0].session->roster().players.size() == (stays ? 3u : 2u) && w.m[0].ls->stats().left_behind == (stays ? 0u : 1u));
        CHECK(stays ? w.m[0].longest > 100 && w.m[0].longest < 130 : w.m[0].longest <= 8);
        CHECK(w.same());
    }
}

// a machine that misses one frame in three: it is in step because the others wait for it, as they always did, no tick is made up for it and it is not
// taken for one that is far away. Where both are so (a round trip longer than its lead) the others no longer wait: it catches up in the frames it does
// not miss, or, if it cannot, it is waited for again
void test_slow_machine() {
    for (uint32_t most : {0u, 6u})
        for (uint64_t trip : {10ull, 40ull})
            for (int fast : {8, 1}) {
                World w(23 + most);
                w.wait_us = 100'000;
                w.max_lead = most;
                w.start();
                w.allow();
                w.m[1].rests = 3;
                w.m[1].catch_up = fast;
                w.round_trip(trip);
                w.frames(3600);
                const auto& s = w.m[0].ls->stats();
                const bool near = trip == 10 || most == 6;
                std::fprintf(stderr, "late: a machine of 40 ticks a second%s, a round trip of %llu ms, a lead of %u at most: %zu ticks in 3600 frames, %llu made up, %d behind\n", fast == 1 ? "" : " that can catch up",
                             static_cast<unsigned long long>(trip), std::max(most, 3u), w.m[0].played.size(), static_cast<unsigned long long>(s.stood_in), w.lag(1));
                CHECK(w.m[0].played.size() > 2300 && w.lag(1) < 20 && w.same() && s.left_behind == 0 && w.m[0].session->roster().players.size() == 3);
                if (near) CHECK(s.stood_in == 0 && s.gone_on == 0);
            }
}

// it never comes back: the session drops it as before, and its hero leaves on every machine
void test_gone() {
    World w(11);
    w.wait_us = 100'000;
    w.start();
    w.allow();
    w.frames(300);
    w.clear();
    w.cut(1, true);
    w.frames(900);
    CHECK(w.m[0].longest <= 8);
    CHECK(w.m[0].session->roster().players.size() == 2);
    const auto& last = w.m[0].played.back();
    CHECK(!pad_record_present(last.data() + kPadRecordSize) && pad_record_present(last.data() + 2 * kPadRecordSize));
    w.m.erase(w.m.begin() + 1);
    CHECK(w.same());
}

// drop-in: while the newcomer takes the host's state, and for a second after it, everybody is waited for
void test_join() {
    World w(13);
    w.wait_us = 100'000;
    w.start(true);
    w.allow();
    w.frames(300);
    w.m.emplace_back();
    w.m[3].session = Session::join(w.net.create(), config("C", 4, true), w.host(), w.now);
    uint32_t at = 0;
    for (int f = 0; f < 600 && (at == 0 || !w.m[3].ls || w.m[3].ls->waiting()); ++f) {
        w.frame();
        Machine& c = w.m[3];
        if (!c.ls) {
            c.session->update(w.now);
            SessionEvent e;
            bool started = false;
            while (c.session->poll(e)) started = started || e.kind == SessionEvent::Kind::kStarted;
            if (started) c.ls = std::make_unique<Lockstep>(*c.session, w.lockstep(c));
        }
        SlotEvent se;
        while (w.m[0].ls->poll_slot_event(se)) at = se.tick;
    }
    CHECK(at != 0);
    w.m[0].ls->may_go_on_without(w.m[3].session->member(), true);
    w.frames(90);  // (the state on its way: 1.5 s)
    CHECK(w.m[0].ls->holding() && w.m[0].ls->tick() == at && w.m[0].ls->stats().stood_in == 0);
    w.m[0].ls->release();
    w.m[3].frozen = true;  // (the newcomer puts it in place: 0.6 s)
    w.frames(36);
    CHECK(w.m[0].ls->stats().stood_in == 0);
    w.m[3].frozen = false;
    w.frames(300);
    CHECK(w.m[0].ls->stats().stood_in == 0 && w.m[3].played.size() > 200);
    bool same = true;
    for (size_t t = 0; t < 200; ++t) same = same && w.m[3].played[t] == w.m[0].played[at + t];
    CHECK(same);
    w.clear();
    w.cut(3, true);
    w.frames(60);
    CHECK(w.m[0].ls->gone_on_without(w.m[3].session->member()) && w.m[0].longest <= 8);
    // out of sync: the same rule for the state given again
    w.cut(3, false);
    w.frames(200);
    const uint64_t made = w.m[0].ls->stats().stood_in;
    CHECK(w.m[0].ls->resync());
    w.frames(60);
    CHECK(w.m[0].ls->holding());
    w.m[0].ls->release();
    w.m[3].frozen = true;
    w.frames(40);
    w.m[3].frozen = false;
    w.frames(200);
    CHECK(w.m[0].ls->stats().stood_in == made);
}

}  // namespace

int main() {
    test_pad();
    test_pad_far();
    for (int gap : {5, 9, 20, 60, 180, 280}) test_silence(static_cast<uint64_t>(20 + gap), gap, false);
    for (int gap : {20, 60, 180}) test_silence(static_cast<uint64_t>(40 + gap), gap, true);
    test_waits();
    for (uint64_t seed : {1ull, 2ull, 3ull}) test_short_gaps(seed);
    for (uint64_t seed = 31; seed < 39; ++seed) test_random(seed);
    test_cannot_catch_up();
    test_silent_while_waited_for();
    test_slow_catch_up();
    for (size_t places : {4, 8})
        for (uint64_t trip : {150, 200, 300})
            for (int gap : {0, 60, 240}) test_far(places, trip, gap);
    for (uint64_t trip : {60, 100, 150, 300}) test_far(4, trip, 0, 0.03);
    test_far(8, 300, 120, 0.03);
    test_far_and_lossy();
    test_far_and_near();
    test_covered();
    test_too_far_for_its_machine();
    test_slow_machine();
    test_gone();
    test_join();
    return finish("net_late");
}
