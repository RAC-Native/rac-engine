// rac/net/progress.h: progress shared by events (online.md 9.21, free mode's F1). Four machines record events at random
// (some the same at once, some never-changing, kinds of both rules) over a bad simulated network; at the end every machine's
// merged state is the same, equal to the merge of every recorded event made on one machine, and the host's log replays to
// it. A member that drops in later gets the state before anything else (synced). Progress next to a Lockstep on one session:
// Lockstep passes Progress's messages on.
#include <rac/net/lockstep.h>
#include <rac/net/progress.h>

#include <algorithm>
#include <memory>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;
std::vector<Merge> kKinds = {Merge::kOr, Merge::kMax, Merge::kOr, Merge::kMax};  // (test_ordered changes it)
constexpr uint64_t kAllBits = 0xffffffffull << 32;

SessionConfig config(std::vector<std::string> names, uint64_t seed, bool progress = true, bool drop_in = false) {
    SessionConfig c;
    c.endpoint.hello.game_id = 4;
    c.endpoint.hello.build = "progress-test";
    c.endpoint.hello.capabilities = {{kCapabilityLockstep, 1, true}, {"progress:toy-1", 1, true}};
    if (progress) c.endpoint.hello.capabilities.push_back({kCapabilityProgress, 1, true});
    c.endpoint.seed = seed;
    c.local_names = std::move(names);
    c.drop_in = drop_in;
    c.max_players = 5;
    return c;
}

struct Machine {
    std::unique_ptr<Session> session;
    std::unique_ptr<Lockstep> ls;  // (test_with_lockstep)
    std::unique_ptr<Progress> p;
    std::map<uint64_t, uint64_t> applied;  // own records and what poll() gave, merged by the game's own hand
    bool on = true;
};

uint64_t merge(Merge m, uint64_t a, uint64_t b) {
    switch (m) {
    case Merge::kOr: return a | b;
    case Merge::kMax: return std::max(a, b);
    case Merge::kLast: return b;
    case Merge::kBits: return kAllBits | (((a & ~(b >> 32)) | (b & (b >> 32))) & 0xffffffffu);
    }
    return a;
}
void merge_into(std::map<uint64_t, uint64_t>& s, uint16_t kind, uint32_t id, uint64_t v) {
    const bool ordered = kKinds[kind] == Merge::kLast || kKinds[kind] == Merge::kBits;
    if (v == 0 && !ordered) return;
    const uint64_t k = (static_cast<uint64_t>(kind) << 32) | id;
    auto it = s.find(k);
    uint64_t x = it != s.end() ? it->second : kKinds[kind] == Merge::kBits ? kAllBits : 0;
    s[k] = merge(kKinds[kind], x, v);
}
// a state with every rule's nothing left out (0; kBits' word with no bit set), to compare states made in different ways
std::map<uint64_t, uint64_t> plain(const std::map<uint64_t, uint64_t>& s) {
    std::map<uint64_t, uint64_t> out;
    for (const auto& [k, v] : s)
        if (v != 0 && v != kAllBits) out.emplace(k, v);
    return out;
}

uint64_t rnd(uint64_t& z) {
    z += 0x9e3779b97f4a7c15ull;
    uint64_t x = z;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}

struct World {
    LoopbackNetwork net;
    uint64_t now = 1'000'000;
    std::vector<Machine> m;
    std::map<uint64_t, uint64_t> reference;  // every recorded event, merged on one machine
    explicit World(uint64_t seed) : net(seed) {}

    void lobby(size_t guests, bool with_lockstep = false, bool drop_in = false) {
        m.resize(1 + guests);
        m[0].session = Session::host(net.create(), config({"H"}, 1, true, drop_in));
        const Address at = m[0].session->endpoint().transport().local_address();
        for (size_t g = 1; g <= guests; ++g)
            m[g].session = Session::join(net.create(), config({"G" + std::to_string(g)}, 1 + g, true, drop_in), at, now);
        for (int i = 0; i < 40; ++i) step_sessions();
        for (auto& x : m) x.session->set_ready(true);
        for (int i = 0; i < 40; ++i) step_sessions();
        CHECK(m[0].session->start(5));
        for (int i = 0; i < 40; ++i) step_sessions();
        for (auto& x : m) make(x, with_lockstep);
    }
    void make(Machine& x, bool with_lockstep) {
        if (with_lockstep) {
            x.ls = std::make_unique<Lockstep>(*x.session, LockstepConfig{4, 3, 0});
            CHECK(x.ls->valid());
        }
        x.p = std::make_unique<Progress>(*x.session, ProgressConfig{kKinds});
        CHECK(x.p->valid());
    }
    void step_sessions() {
        now += kStep;
        net.set_time(now);
        for (auto& x : m) {
            x.session->update(now);
            SessionEvent e;
            while (x.session->poll(e)) {
            }
        }
    }
    void record(Machine& x, uint16_t kind, uint32_t id, uint64_t v) {
        x.p->record(kind, id, v);
        merge_into(x.applied, kind, id, v);
        merge_into(reference, kind, id, v);
    }
    // one frame of every machine: its session's events (through its Lockstep when it has one), its updates, its polls
    void frame() {
        now += kStep;
        net.set_time(now);
        for (auto& x : m) {
            if (!x.on || !x.p) continue;
            SessionEvent e;
            if (x.ls) {
                x.ls->update(now);
                while (x.ls->poll(e)) x.p->on_event(e);
                if (x.ls->needs_input()) {
                    std::vector<uint8_t> in(x.ls->local_count() * 4, 0);
                    x.ls->submit(in.data());
                }
                std::vector<uint8_t> all;
                while (x.ls->advance(all)) {
                }
            } else {
                x.session->update(now);
                while (x.session->poll(e)) x.p->on_event(e);
            }
            x.p->update(now);
            ProgressEvent ev;
            while (x.p->poll(ev)) merge_into(x.applied, ev.kind, ev.id, ev.value);
        }
    }
    // a burst of random events on random machines; `same`: some events made by two machines in one frame
    void random_events(uint64_t& z, int frames, bool same) {
        for (int f = 0; f < frames; ++f) {
            for (auto& x : m) {
                if (!x.on || !x.p || rnd(z) % 4 != 0) continue;
                const auto kind = static_cast<uint16_t>(rnd(z) % kKinds.size());
                const auto id = static_cast<uint32_t>(rnd(z) % 64);
                const uint64_t v = kKinds[kind] == Merge::kOr ? (1ull << (rnd(z) % 64)) : rnd(z) % 1000;
                record(x, kind, id, v);
                if (same && rnd(z) % 8 == 0) record(m[(rnd(z) % m.size())], kind, id, v);
            }
            frame();
        }
    }
    void settle(int frames) {
        for (int f = 0; f < frames; ++f) frame();
    }
    void check_equal() {
        for (auto& x : m) {
            if (!x.on) continue;
            CHECK(x.p->synced());
            CHECK(x.p->state() == reference);
            CHECK(x.applied == reference);  // (the game's own merge of its records and its polls: nothing missed)
        }
        std::map<uint64_t, uint64_t> replay;  // the host's log, replayed
        for (const ProgressEvent& ev : m[0].p->log()) merge_into(replay, ev.kind, ev.id, ev.value);
        CHECK(replay == reference);
    }
};

void test_merged(uint64_t seed, bool lossy) {
    World w(seed);
    w.lobby(3);
    if (lossy) w.net.set_conditions({30'000, 20'000, 0.1, 0.05});
    uint64_t z = seed;
    w.random_events(z, 600, true);
    w.settle(400);
    w.check_equal();
    CHECK(w.reference.size() > 100);
    for (auto& x : w.m) CHECK(x.p->log_seen() <= w.m[0].p->log().size() && x.p->stats().refused == 0);
}

void test_rules() {
    World w(3);
    w.lobby(1);
    Machine& h = w.m[0];
    Machine& g = w.m[1];
    CHECK(!h.p->record(9, 1, 1));         // an unknown kind
    CHECK(!h.p->record(0, 1, 0));         // nothing
    CHECK(g.p->record(1, 7, 50));         // max
    CHECK(!g.p->record(1, 7, 40));        // smaller: no change
    CHECK(g.p->record(0, 7, 0x1));        // or
    CHECK(g.p->record(0, 7, 0x4));
    CHECK(!g.p->record(0, 7, 0x5));       // nothing new
    w.reference = {{(1ull << 32) | 7, 50}, {7, 0x5}};
    g.applied = w.reference;
    w.settle(60);
    CHECK(h.p->value(1, 7) == 50 && h.p->value(0, 7) == 5);
    CHECK(h.p->log().size() == 3);  // (the guest's three changes, each an entry; the second or's value is 0x5)
    CHECK(h.p->stats().refused == 1);  // (the unknown kind)
    h.applied = w.reference;
    w.check_equal();
}

// kLast and kBits: values that also go back (rac1's row 3005, a bit cleared again by a switch's reset). Every machine ends
// with the host's value, the game's own applying of its writes and its polls too, and the host's log replays to it; a bit one
// machine clears after another set it stays clear (kOr would set it again); two machines writing two bits of one word in the
// same frame both keep theirs; a member that comes later gets the words whole.
void test_ordered(uint64_t seed, bool lossy) {
    const auto kept = kKinds;
    kKinds = {Merge::kLast, Merge::kBits, Merge::kOr};
    {
        World w(seed);
        w.lobby(3, false, true);
        Machine& h = w.m[0];
        Machine& a = w.m[1];
        Machine& b = w.m[2];
        CHECK(a.p->record(1, 5, (0x1ull << 32) | 0x1));   // a sets bit 0
        w.settle(60);
        CHECK(h.p->value(1, 5) == (kAllBits | 0x1) && b.p->value(1, 5) == (kAllBits | 0x1));
        CHECK(b.p->record(1, 5, (0x1ull << 32) | 0x0));   // b clears it
        CHECK(a.p->record(0, 9, 7));
        w.settle(60);
        for (auto& x : w.m) CHECK(x.p->value(1, 5) == kAllBits && x.p->value(0, 9) == 7);
        CHECK(a.p->record(0, 9, 0));                       // kLast: 0 is a value
        CHECK(a.p->record(1, 6, (0x2ull << 32) | 0x2));    // two bits of one word in one frame, by two machines
        CHECK(b.p->record(1, 6, (0x8ull << 32) | 0x8));
        CHECK(!b.p->record(1, 6, (0x8ull << 32) | 0x8));   // (nothing new)
        w.settle(60);
        for (auto& x : w.m) CHECK(x.p->value(0, 9) == 0 && x.p->value(1, 6) == (kAllBits | 0xa));
        CHECK(h.p->value(1, 77) == kAllBits && h.p->value(0, 77) == 0);  // (never written: no bit, 0)

        if (lossy) w.net.set_conditions({30'000, 20'000, 0.1, 0.05});
        uint64_t z = seed;
        for (int f = 0; f < 600; ++f) {
            for (auto& x : w.m) {
                if (rnd(z) % 3 != 0) continue;
                const auto kind = static_cast<uint16_t>(rnd(z) % kKinds.size());
                const auto id = static_cast<uint32_t>(rnd(z) % 24);
                uint64_t v = rnd(z) % 4;
                if (kKinds[kind] == Merge::kBits) {
                    const uint64_t bit = 1ull << (rnd(z) % 8);
                    v = (bit << 32) | (rnd(z) % 2 ? bit : 0);
                } else if (kKinds[kind] == Merge::kOr) {
                    v = 1ull << (rnd(z) % 16);
                }
                x.p->record(kind, id, v);
                merge_into(x.applied, kind, id, v);
            }
            w.frame();
        }
        w.settle(400);
        const auto want = plain(h.p->state());
        CHECK(want.size() > 20);
        for (auto& x : w.m) {
            CHECK(plain(x.p->state()) == want);
            CHECK(plain(x.applied) == want);  // (its own writes and its polls, applied in order)
            CHECK(x.p->stats().refused == 0);
        }
        std::map<uint64_t, uint64_t> replay;
        for (const ProgressEvent& ev : h.p->log()) merge_into(replay, ev.kind, ev.id, ev.value);
        CHECK(plain(replay) == want);

        // one more member, later: the words whole
        w.net.set_conditions({});
        w.m.emplace_back();
        Machine& c = w.m.back();
        c.session = Session::join(w.net.create(), config({"C"}, 99, true, true),
                                  w.m[0].session->endpoint().transport().local_address(), w.now);
        for (int f = 0; f < 600 && !c.p; ++f) {
            c.session->update(w.now);
            SessionEvent e;
            bool started = false;
            while (c.session->poll(e)) started = started || e.kind == SessionEvent::Kind::kStarted;
            if (started) w.make(c, false);
            w.frame();
        }
        CHECK(c.p != nullptr);
        if (!c.p) {
            kKinds = kept;
            return;
        }
        for (int f = 0; f < 600 && !c.p->synced(); ++f) w.frame();
        CHECK(c.p->synced());
        CHECK(plain(c.p->state()) == want);
    }
    kKinds = kept;
}

void test_late_member(uint64_t seed) {
    // a member that drops in after many events: synced() with the merged state, then the events from there
    World w(seed);
    w.lobby(2, false, true);
    w.net.set_conditions({20'000, 10'000, 0.05, 0.02});
    uint64_t z = seed;
    w.random_events(z, 300, false);
    w.m.emplace_back();
    Machine& c = w.m.back();
    const Address at = w.m[0].session->endpoint().transport().local_address();
    c.session = Session::join(w.net.create(), config({"C"}, 9, true, true), at, w.now);
    for (int f = 0; f < 600 && !c.p; ++f) {
        c.session->update(w.now);
        SessionEvent e;
        bool started = false;
        while (c.session->poll(e)) started = started || e.kind == SessionEvent::Kind::kStarted;
        if (started) w.make(c, false);
        w.frame();
    }
    CHECK(c.p != nullptr);
    if (!c.p) return;
    for (int f = 0; f < 600 && !c.p->synced(); ++f) w.frame();
    CHECK(c.p->synced());
    CHECK(c.p->state() == w.reference);  // (the others recorded nothing meanwhile: the state at its join)
    CHECK(c.p->log_seen() == w.m[0].p->log().size());
    w.random_events(z, 300, true);
    w.settle(400);
    w.check_equal();
}

void test_greedy_member() {
    // a member that asks for the state over and over gets it once a second; one whose counter never stops does not grow the
    // host's log for good, and the short log still replays to the state
    World w(5);
    w.lobby(2);
    Machine& h = w.m[0];
    Machine& g = w.m[1];
    ProgressConfig pc{kKinds};
    pc.max_log = 1000;
    h.p = std::make_unique<Progress>(*h.session, pc);
    for (uint32_t id = 1; id <= 100; ++id) w.record(h, 0, id, 1);
    w.settle(30);
    const uint64_t before = h.p->stats().messages_sent;
    for (int f = 0; f < 120; ++f) {
        for (int i = 0; i < 20; ++i) g.session->send(kHostMember, Channel::kReliable, 26, nullptr, 0);  // kAsk
        w.frame();
    }
    const uint64_t answers = (h.p->stats().messages_sent - before) / 3;  // (two of events, the end)
    CHECK(answers >= 1 && answers <= 3);
    size_t longest = 0;
    for (uint64_t v = 1; v <= 5000; ++v) {
        w.record(g, 1, 7, v);
        if (v % 10 == 0) w.frame();
        longest = std::max(longest, h.p->log().size());
    }
    w.settle(120);
    CHECK(longest <= 1060 && h.p->log_rewritten() > 0);
    std::map<uint64_t, uint64_t> replay;
    for (const ProgressEvent& ev : h.p->log()) merge_into(replay, ev.kind, ev.id, ev.value);
    CHECK(replay == h.p->state());
    w.check_equal();
}

void test_with_lockstep() {
    // Progress beside a Lockstep: its messages pass through Lockstep::poll to the game
    World w(17);
    w.lobby(2, true);
    w.net.set_conditions({20'000, 10'000, 0.05, 0.02});
    uint64_t z = 17;
    w.random_events(z, 300, true);
    w.settle(300);
    w.check_equal();
    for (auto& x : w.m) {
        CHECK(x.ls->tick() > 250);  // (the stream ran meanwhile)
        if (x.ls->tick() <= 250) std::fprintf(stderr, "tick %u input %u\n", x.ls->tick(), x.ls->input_tick());
    }
}

void test_needs_capability() {
    LoopbackNetwork net(1);
    auto s = Session::host(net.create(), config({"H"}, 1, false));
    Progress p(*s, ProgressConfig{kKinds});
    CHECK(!p.valid());
    auto s2 = Session::host(net.create(), config({"H"}, 2));
    Progress p2(*s2, ProgressConfig{});
    CHECK(!p2.valid());  // (no kinds)
}

}  // namespace

int main() {
    test_needs_capability();
    test_rules();
    test_merged(101, false);
    test_merged(102, true);
    test_merged(103, true);
    test_late_member(111);
    test_ordered(121, false);
    test_ordered(122, true);
    test_greedy_member();
    test_with_lockstep();
    return finish("net_progress");
}
