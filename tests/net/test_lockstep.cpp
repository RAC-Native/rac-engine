// rac/net/lockstep.h: a deterministic toy simulation run on three machines (four players: one machine has two) over a bad
// simulated network. Every machine must compute the same state at every tick, equal to a run on one machine fed the inputs
// each player gave; a machine whose sim goes wrong is found by the checksums; a member who leaves does not stop the others.
#include <rac/net/lockstep.h>

#include <algorithm>
#include <cstring>
#include <memory>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;
constexpr size_t kInput = 4;  // dx, dy, buttons, pad

// the toy sim: positions, health and a random state that every input stirs
struct Sim {
    std::vector<int32_t> x, y, hp;
    uint64_t rng = 0x5eed;
    explicit Sim(size_t slots) : x(slots, 0), y(slots, 0), hp(slots, 100) {}
    void step(const std::vector<uint8_t>& in) {
        const size_t n = x.size();
        for (size_t s = 0; s < n; ++s) {
            const auto* p = in.data() + s * kInput;
            x[s] += static_cast<int8_t>(p[0]);
            y[s] += static_cast<int8_t>(p[1]);
            if (p[2] & 1) hp[(rng >> 33) % n] -= 1 + static_cast<int32_t>(s);
            rng = rng * 6364136223846793005ull + 1442695040888963407ull + p[0] * 31u + p[1] * 7u + p[2];
        }
    }
    uint64_t hash() const {
        uint64_t h = 1469598103934665603ull;
        auto mix = [&](uint64_t v) {
            for (int i = 0; i < 8; ++i) h = (h ^ ((v >> (8 * i)) & 0xff)) * 1099511628211ull;
        };
        for (size_t s = 0; s < x.size(); ++s) {
            mix(static_cast<uint32_t>(x[s]));
            mix(static_cast<uint32_t>(y[s]));
            mix(static_cast<uint32_t>(hp[s]));
        }
        mix(rng);
        return h;
    }
};

// what a player presses at a tick: a function of who and when, so the reference can be made without the network
void press(uint8_t member, uint8_t local, uint32_t tick, uint8_t* out) {
    uint64_t z = (static_cast<uint64_t>(member) << 40) ^ (static_cast<uint64_t>(local) << 32) ^ tick;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    out[0] = static_cast<uint8_t>(z);
    out[1] = static_cast<uint8_t>(z >> 8);
    out[2] = static_cast<uint8_t>(z >> 16) & 1;
    out[3] = 0;
}

SessionConfig config(std::vector<std::string> names, uint64_t seed) {
    SessionConfig c;
    c.endpoint.hello.game_id = 4;
    c.endpoint.hello.build = "lockstep-test";
    c.endpoint.hello.capabilities = {{kCapabilityLockstep, 1, true}, {"sim:toy-1", 1, true}};
    c.endpoint.seed = seed;
    c.local_names = std::move(names);
    return c;
}

struct Machine {
    std::unique_ptr<Session> session;
    std::unique_ptr<Lockstep> ls;
    std::unique_ptr<Sim> sim;
    std::vector<uint64_t> hashes;  // after each tick
    bool alive = true;
    int corrupt_at = -1;  // a tick whose step this machine gets wrong
    std::vector<std::pair<uint32_t, uint8_t>> desyncs;
};

struct World {
    LoopbackNetwork net;
    uint64_t now = 1'000'000;
    std::vector<Machine> m;
    uint32_t max_lead = 0;     // LockstepConfig::max_lead
    bool send_at_once = false;  // LockstepConfig::send_at_once
    bool one_a_frame = false;  // at most one tick a frame, as a game at its own rate (else every tick that is here)
    std::vector<uint64_t> waits = std::vector<uint64_t>(8, 0);  // by machine: the frames without a tick (one_a_frame)
    explicit World(uint64_t seed) : net(seed) {}

    void lobby(bool dedicated = false) {
        m.resize(3);
        m[0].session = Session::host(net.create(), config(dedicated ? std::vector<std::string>{} : std::vector<std::string>{"H"}, 1));
        const Address at = m[0].session->endpoint().transport().local_address();
        m[1].session = Session::join(net.create(), config({"A0", "A1"}, 2), at, now);
        m[2].session = Session::join(net.create(), config({"B"}, 3), at, now);
        for (int i = 0; i < 40; ++i) step_sessions();
        for (auto& x : m) x.session->set_ready(true);
        for (int i = 0; i < 40; ++i) step_sessions();
        CHECK(m[0].session->start(7));
        for (int i = 0; i < 40; ++i) step_sessions();
        for (auto& x : m) {
            CHECK(x.session->roster().phase == Roster::Phase::kRunning);
            x.ls = std::make_unique<Lockstep>(*x.session, with_lead(LockstepConfig{kInput, 4, 30}));
            CHECK(x.ls->valid());
            if (!x.ls->valid()) std::fprintf(stderr, "lockstep: %s\n", x.ls->error().c_str());
            x.sim = std::make_unique<Sim>(x.ls->slot_count());
        }
    }
    LockstepConfig with_lead(LockstepConfig c) const {
        c.max_lead = max_lead;
        c.send_at_once = send_at_once;
        return c;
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
    // one frame of every live machine
    void frame() {
        now += kStep;
        net.set_time(now);
        for (auto& x : m) {
            if (!x.alive) continue;
            x.ls->update(now);
            SessionEvent e;
            while (x.ls->poll(e)) {
            }
            for (int k = 0; k < (max_lead ? 2 : 1) && x.ls->needs_input(); ++k) {
                std::vector<uint8_t> in(x.ls->local_count() * kInput);
                for (size_t l = 0; l < x.ls->local_count(); ++l)
                    press(x.session->member(), static_cast<uint8_t>(l), x.ls->input_tick(), in.data() + l * kInput);
                CHECK(x.ls->submit(in.data()));
            }
            std::vector<uint8_t> all;
            bool stepped = false;
            while (!(one_a_frame && stepped) && x.ls->advance(all)) {
                stepped = true;
                const uint32_t t = x.ls->tick() - 1;
                x.sim->step(all);
                if (static_cast<int>(t) == x.corrupt_at) x.sim->x[0] += 1;
                x.hashes.push_back(x.sim->hash());
                if (x.ls->checksum_due(t)) x.ls->report_checksum(t, x.sim->hash());
            }
            if (!stepped) ++waits[static_cast<size_t>(&x - m.data())];
            uint32_t dt;
            uint8_t dm;
            while (x.ls->poll_desync(dt, dm)) x.desyncs.push_back({dt, dm});
        }
    }
    size_t min_ticks() const {
        size_t n = SIZE_MAX;
        for (auto& x : m)
            if (x.alive) n = std::min(n, x.hashes.size());
        return n;
    }
};

// the run on one machine with the inputs every player gave
std::vector<uint64_t> reference(const Roster& r, size_t slots, uint32_t delay, size_t ticks) {
    Sim sim(slots);
    std::vector<uint64_t> out;
    for (uint32_t t = 0; t < ticks; ++t) {
        std::vector<uint8_t> in(slots * kInput, 0);
        if (t >= delay)
            for (const SessionPlayer& p : r.players) press(p.member, p.local_index, t, in.data() + p.slot * kInput);
        sim.step(in);
        out.push_back(sim.hash());
    }
    return out;
}

void test_in_sync(uint64_t seed) {
    World w(seed);
    w.lobby();
    w.net.set_conditions({30'000, 20'000, 0.1, 0.05});
    for (int f = 0; f < 3000 && w.min_ticks() < 600; ++f) w.frame();
    CHECK(w.min_ticks() >= 600);
    const auto ref = reference(w.m[0].session->roster(), w.m[0].ls->slot_count(), 4, 600);
    for (auto& x : w.m) {
        bool same = x.hashes.size() >= 600;
        for (size_t t = 0; t < 600 && same; ++t) same = x.hashes[t] == ref[t];
        CHECK(same);
        CHECK(x.desyncs.empty());
    }
    CHECK(w.m[0].ls->slot_count() == 4);
    CHECK(w.m[1].ls->local_count() == 2);
}

void test_dedicated() {
    // a host with no player (a dedicated server): it completes and relays the guests' ticks and compares their hashes
    World w(31);
    w.lobby(true);
    w.net.set_conditions({30'000, 20'000, 0.1, 0.05});
    w.m[0].alive = false;  // (it simulates nothing: its loop is below)
    for (int f = 0; f < 3000 && w.min_ticks() < 400; ++f) {
        w.m[0].ls->update(w.now + kStep);
        w.frame();
    }
    CHECK(w.min_ticks() >= 400);
    CHECK(w.m[0].ls->local_count() == 0 && !w.m[0].ls->needs_input());
    CHECK(w.m[0].ls->slot_count() == 3);
    const auto ref = reference(w.m[0].session->roster(), 3, 4, 400);
    for (size_t k : {size_t(1), size_t(2)}) {
        bool same = true;
        for (size_t t = 0; t < 400 && same; ++t) same = w.m[k].hashes[t] == ref[t];
        CHECK(same);
    }
    // a guest whose sim goes wrong is found by the dedicated host among the guests' hashes
    w.m[2].corrupt_at = static_cast<int>(w.m[2].hashes.size()) + 10;
    const size_t from = w.min_ticks();
    for (int f = 0; f < 3000 && w.min_ticks() < from + 100; ++f) {
        w.m[0].ls->update(w.now + kStep);
        w.frame();
    }
    // (two guests, two hashes: a tie, so both are named; with three or more the majority's are not)
    uint32_t dt;
    uint8_t dm;
    bool named = false;
    while (w.m[0].ls->poll_desync(dt, dm)) named = named || dm == w.m[2].session->member();
    CHECK(named);
}

void test_made_up_checksums(bool dedicated) {
    // a guest that reports hashes of ticks nobody has played, of the same tick again and of one long gone: none is kept, none
    // counts, and the others are not accused
    World w(17);
    w.lobby(dedicated);
    if (dedicated) w.m[0].alive = false;
    auto run = [&](size_t ticks) {
        for (int f = 0; f < 3000 && w.min_ticks() < ticks; ++f) {
            if (dedicated) w.m[0].ls->update(w.now + kStep);
            w.frame();
        }
    };
    run(100);
    Session& hostile = *w.m[2].session;
    auto report = [&](uint32_t tick) {
        std::vector<uint8_t> body;
        Writer b(body);
        b.u32(tick);
        b.u64(0xbadbadbad);
        CHECK(hostile.send(kHostMember, Channel::kReliable, 18, body.data(), body.size()));  // kChecksum
    };
    for (uint32_t i = 1; i <= 100; ++i) report(1'000'020 + 30 * i);
    for (uint32_t i = 0; i < 100; ++i) report(30 * (i % 3));
    run(300);
    LockstepConfig many{1, 4, 30};
    many.capacity = 65;
    CHECK(!Lockstep(*w.m[0].session, many).valid());  // (a tick's slots are the bits of a u64)
    many.capacity = 64;
    CHECK(Lockstep(*w.m[0].session, many).valid());
    CHECK(w.m[0].ls->stats().checksums_refused == 200);
    uint32_t dt;
    uint8_t dm;
    CHECK(!w.m[0].ls->poll_desync(dt, dm));
    for (auto& x : w.m) CHECK(x.desyncs.empty());
}

void test_desync() {
    World w(11);
    w.lobby();
    w.net.set_conditions({20'000, 10'000, 0.05, 0.0});
    w.m[1].corrupt_at = 290;  // (A's state goes wrong after tick 290: the checksum at 300 shows it)
    for (int f = 0; f < 3000 && w.min_ticks() < 400; ++f) w.frame();
    const uint8_t a = w.m[1].session->member();
    for (auto& x : w.m) {
        CHECK(!x.desyncs.empty());
        if (!x.desyncs.empty()) CHECK(x.desyncs[0].first == 300 && x.desyncs[0].second == a);
    }
}

void test_leave() {
    World w(21);
    w.lobby();
    w.net.set_conditions({20'000, 10'000, 0.05, 0.02});
    for (int f = 0; f < 3000 && w.m[2].hashes.size() < 200; ++f) w.frame();
    const Roster at_start = w.m[0].session->roster();
    w.m[2].session->leave(w.now);
    w.m[2].alive = false;
    for (int f = 0; f < 3000 && w.min_ticks() < 500; ++f) w.frame();
    CHECK(w.min_ticks() >= 500);
    bool same = true;
    for (size_t t = 0; t < 500 && same; ++t) same = w.m[0].hashes[t] == w.m[1].hashes[t];
    CHECK(same);
    // up to the leave, B's inputs were its own: the same as the reference (B had simulated 200 ticks, so the host had
    // completed them with its inputs)
    const auto ref = reference(at_start, 4, 4, 200);
    bool before = true;
    for (size_t t = 0; t < 200 && before; ++t) before = w.m[0].hashes[t] == ref[t];
    CHECK(before);
    CHECK(w.m[0].desyncs.empty() && w.m[1].desyncs.empty());
}

// out of sync (online.md 9.29): machine `bad`'s state goes wrong at tick 200 of 600. The host asks once, every machine stops at
// the same T, the others take the host's state there (here: a copy of its sim), and no later tick is out of sync.
void test_resync(uint64_t seed, int bad) {
    World w(seed);
    w.lobby();
    w.net.set_conditions({20'000, 10'000, 0.05, 0.02});
    w.m[static_cast<size_t>(bad)].corrupt_at = 200;
    CHECK(!w.m[1].ls->resync());  // (a guest does not decide)
    std::vector<uint32_t> at(3, 0);
    int asked = 0;
    size_t seen = 0;
    bool released = false;
    for (int f = 0; f < 6000 && w.min_ticks() < 600; ++f) {
        w.frame();
        if (asked == 0 && w.m[0].desyncs.size() > seen) {
            CHECK(w.m[0].ls->resync());
            CHECK(!w.m[0].ls->resync());  // (one at a time)
            CHECK(w.m[0].ls->resync_members().size() == 2);
            ++asked;
            for (auto& x : w.m) x.desyncs.clear();
        }
        for (size_t i = 0; i < 3; ++i) {
            uint32_t t = 0;
            while (w.m[i].ls->poll_resync(t)) {
                CHECK(at[i] == 0);
                at[i] = t;
            }
        }
        if (asked == 1 && !released && at[1] != 0 && at[2] != 0 && w.m[0].ls->holding() && w.m[1].ls->tick() == at[0] &&
            w.m[2].ls->tick() == at[0]) {
            for (size_t i = 1; i < 3; ++i) *w.m[i].sim = *w.m[0].sim, w.m[i].desyncs.clear();
            w.m[0].ls->release();
            released = true;
        }
    }
    CHECK(asked == 1 && released);
    if (!released) return;
    CHECK(at[0] > 200 && at[1] == at[0] && at[2] == at[0]);
    CHECK(w.min_ticks() >= 600);
    for (auto& x : w.m) CHECK(x.desyncs.empty());
    bool same = true;
    for (size_t t = at[0]; t < 600 && same; ++t) same = w.m[1].hashes[t] == w.m[0].hashes[t] && w.m[2].hashes[t] == w.m[0].hashes[t];
    CHECK(same);
}

// drop-in (online.md 9.20): a fourth machine joins the running game at about tick 300 of 600. The host holds the stream at
// the join's tick T, hands the newcomer its state at T (here: a copy of its sim, the game's transfer), and releases. Every
// machine's hashes equal a single-machine run in which the new slot is zeros before T and the newcomer's from T.
void test_drop_in(uint64_t seed, bool reuse) {
    World w(seed);
    auto dconfig = [](std::vector<std::string> names, uint64_t s) {
        SessionConfig c = config(std::move(names), s);
        c.drop_in = true;
        c.max_players = 5;
        return c;
    };
    const LockstepConfig lc{kInput, 4, 30, 0, true, 16'667, 5, true};
    w.m.resize(3);
    w.m[0].session = Session::host(w.net.create(), dconfig({"H"}, 1));
    const Address at = w.m[0].session->endpoint().transport().local_address();
    w.m[1].session = Session::join(w.net.create(), dconfig({"A0", "A1"}, 2), at, w.now);
    w.m[2].session = Session::join(w.net.create(), dconfig({"B"}, 3), at, w.now);
    for (int i = 0; i < 40; ++i) w.step_sessions();
    for (auto& x : w.m) x.session->set_ready(true);
    for (int i = 0; i < 40; ++i) w.step_sessions();
    CHECK(w.m[0].session->start(9));
    for (int i = 0; i < 40; ++i) w.step_sessions();
    for (auto& x : w.m) {
        x.ls = std::make_unique<Lockstep>(*x.session, lc);
        CHECK(x.ls->valid() && x.ls->slot_count() == 5);
        x.sim = std::make_unique<Sim>(x.ls->slot_count());
    }
    w.net.set_conditions({20'000, 10'000, 0.05, 0.02});
    const Roster at_start = w.m[0].session->roster();
    if (reuse) {  // (B leaves at 150: the newcomer then takes B's slot, 3)
        for (int f = 0; f < 3000 && w.m[2].hashes.size() < 150; ++f) w.frame();
        w.m[2].session->leave(w.now);
        w.m[2].alive = false;
    }
    for (int f = 0; f < 3000 && w.min_ticks() < 300; ++f) w.frame();
    // the newcomer
    w.m.emplace_back();
    Machine& c = w.m.back();
    c.session = Session::join(w.net.create(), dconfig({"C"}, 4), at, w.now);
    c.alive = false;  // (frame() skips it until its Lockstep is made)
    bool made = false, released = false;
    uint32_t join_tick = 0;
    uint8_t joined_member = kNoMember;
    std::vector<uint8_t> joined_slots;
    std::vector<uint64_t> host_at_t;  // (the host's hashes before T: the newcomer's history starts at T)
    for (int f = 0; f < 6000 && (!released || w.min_ticks() < 600); ++f) {
        if (!made) {
            c.session->update(w.now);
            SessionEvent e;
            bool started = false;
            while (c.session->poll(e)) started = started || e.kind == SessionEvent::Kind::kStarted;
            if (started) {
                CHECK(c.session->joined_running());
                c.ls = std::make_unique<Lockstep>(*c.session, lc);
                CHECK(c.ls->valid() && c.ls->waiting());
                c.sim = std::make_unique<Sim>(c.ls->slot_count());
                made = true;
            }
        }
        w.frame();
        if (made && !c.alive) {  // (its Lockstep before the host's state: only its session's traffic, no ticks)
            c.ls->update(w.now);
            SessionEvent e;
            while (c.ls->poll(e)) {
            }
        }
        SlotEvent se;
        while (w.m[0].ls->poll_slot_event(se)) {
            join_tick = se.tick;
            joined_member = se.member;
            joined_slots = se.slots;
        }
        // the host held at T: the newcomer takes the host's state there (the game's transfer), then the stream goes on
        if (!released && made && w.m[0].ls->holding() && !c.ls->waiting()) {
            CHECK(c.ls->tick() == join_tick);
            *c.sim = *w.m[0].sim;
            c.hashes.assign(w.m[0].hashes.begin(), w.m[0].hashes.end());
            c.alive = true;
            w.m[0].ls->release();
            released = true;
        }
    }
    CHECK(released);
    if (!reuse) {  // a machine without drop-in is told the game runs, and changes nothing
        auto late = Session::join(w.net.create(), config({"D"}, 5), at, w.now);
        bool refused = false;
        for (int f = 0; f < 200 && !refused; ++f) {
            w.frame();
            late->update(w.now);
            SessionEvent e;
            while (late->poll(e)) refused = refused || (e.kind == SessionEvent::Kind::kEnded && e.reason == Reason::kSessionRunning);
        }
        CHECK(refused);
    }
    CHECK(w.min_ticks() >= 600);
    CHECK(joined_member == c.session->member());
    CHECK(join_tick >= 300);
    CHECK(joined_slots.size() == 1 && joined_slots[0] == (reuse ? 3 : 4));
    // every live machine the same, and the reference: the original players from the delay (B to its leave: compared up to
    // there only when it stays), the newcomer from T
    Sim sim(5);
    bool same = true;
    for (uint32_t t = 0; t < 600 && same; ++t) {
        std::vector<uint8_t> in(5 * kInput, 0);
        if (t >= 4)
            for (const SessionPlayer& p : at_start.players)
                if (!reuse || p.member != w.m[2].session->member()) press(p.member, p.local_index, t, in.data() + p.slot * kInput);
        if (t >= join_tick) press(joined_member, 0, t, in.data() + joined_slots[0] * kInput);
        sim.step(in);
        if (!reuse || t >= 300)  // (with B gone, its records up to its leave are not modelled here: compare the machines below)
            same = w.m[0].hashes[t] == sim.hash() || reuse;
    }
    if (!reuse) CHECK(same);
    for (auto& x : w.m) {
        if (!x.alive) continue;
        bool eq = x.hashes.size() >= 600;
        for (size_t t = 0; t < 600 && eq; ++t) eq = x.hashes[t] == w.m[0].hashes[t];
        CHECK(eq);
        CHECK(x.desyncs.empty());
    }
}

}  // namespace

// a machine that calls update() in a tight loop while nothing changes (a guest waiting for the host's state, rac1's
// flood, online.md 9.25): its input messages go out again at most every 4 ms, not on every call; the play then goes on
void test_wait_loop_quiet() {
    World w(21);
    w.lobby();
    for (int f = 0; f < 60; ++f) w.frame();
    const uint64_t before = w.m[1].ls->stats().messages_sent;
    for (int i = 0; i < 20000; ++i) w.m[1].ls->update(w.now + static_cast<uint64_t>(i) * 5);  // (100 ms in 5 us calls)
    const uint64_t sent = w.m[1].ls->stats().messages_sent - before;
    CHECK(sent <= 30);
    if (sent > 30) std::fprintf(stderr, "a waiting guest sent %llu messages in 100 ms\n", static_cast<unsigned long long>(sent));
    w.now += 100'000;
    for (int f = 0; f < 600 && w.min_ticks() < 300; ++f) w.frame();
    CHECK(w.min_ticks() >= 300);
    for (auto& x : w.m) CHECK(x.desyncs.empty());
}

// the guests' lead follows the network (online.md 9.31): on a poor wifi the host raises it and the waits nearly end, the
// records the same as ever; a single late moment changes nothing; on a good network again it comes back down
void test_lead(uint64_t seed) {
    // as before; the inputs sent at once; and the lead too
    uint64_t waits[3] = {};
    for (int k = 0; k < 3; ++k) {
        const bool on = k == 2;
        World w(seed);
        w.max_lead = on ? 9 : 0;
        w.send_at_once = k != 0;
        w.one_a_frame = true;
        w.lobby();
        w.net.set_conditions({15'000, 25'000, 0.03, 0});
        for (int f = 0; f < 1200; ++f) w.frame();
        const uint64_t before = w.waits[0];
        for (int f = 0; f < 3000; ++f) w.frame();
        waits[k] = w.waits[0] - before;
        const uint32_t high = w.m[1].ls->lead();
        CHECK(on ? high > 4 && high <= 9 : high == 4);
        CHECK(w.m[0].ls->lead() == 4);
        w.net.set_conditions({1'000, 1'000, 0, 0});
        for (int f = 0; f < 60 * 60 * 5; ++f) w.frame();
        CHECK(w.m[1].ls->lead() == 4);
        if (on) std::fprintf(stderr, "lead: %u on the poor network, %u on the good one after\n", high, w.m[1].ls->lead());
        const size_t n = w.min_ticks();
        CHECK(n > 15000);
        const auto ref = reference(w.m[0].session->roster(), w.m[0].ls->slot_count(), 4, n);
        for (auto& x : w.m) {
            CHECK(std::equal(ref.begin(), ref.end(), x.hashes.begin()));
            CHECK(x.desyncs.empty());
        }
    }
    std::fprintf(stderr, "lead: the host waited %llu of 3000 frames, %llu with the inputs sent at once, %llu with the lead too\n",
                 static_cast<unsigned long long>(waits[0]), static_cast<unsigned long long>(waits[1]), static_cast<unsigned long long>(waits[2]));
    CHECK(waits[1] * 3 < waits[0] * 2);
    CHECK(waits[2] * 20 < waits[1]);
}

void test_lead_one_late() {
    World w(71);
    w.max_lead = 9;
    w.send_at_once = true;
    w.one_a_frame = true;
    w.lobby();
    w.net.set_conditions({2'000, 1'000, 0, 0});
    for (int f = 0; f < 900; ++f) w.frame();
    w.net.set_conditions({120'000, 0, 0, 0});
    for (int f = 0; f < 6; ++f) w.frame();
    w.net.set_conditions({2'000, 1'000, 0, 0});
    for (int f = 0; f < 600; ++f) w.frame();
    CHECK(w.waits[0] > 0);
    CHECK(w.m[1].ls->lead() == 4 && w.m[2].ls->lead() == 4);
}

int main() {
    for (uint64_t seed : {61ull, 62ull, 63ull}) test_lead(seed);
    test_lead_one_late();
    test_wait_loop_quiet();
    for (uint64_t seed : {1ull, 2ull, 3ull}) test_in_sync(seed);
    test_made_up_checksums(false);
    test_made_up_checksums(true);
    test_desync();
    test_leave();
    test_dedicated();
    for (uint64_t seed = 51; seed < 55; ++seed) test_resync(seed, static_cast<int>(seed % 3));
    test_drop_in(41, false);
    test_drop_in(42, true);
    return finish("net_lockstep");
}
