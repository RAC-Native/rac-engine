// rac/net/lockstep.h: a deterministic toy simulation run on three machines (four players: one machine has two) over a bad
// simulated network. Every machine must compute the same state at every tick, equal to a run on one machine fed the inputs
// each player gave; a machine whose sim goes wrong is found by the checksums; a member who leaves does not stop the others.
#include <rac/net/lockstep.h>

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
            x.ls = std::make_unique<Lockstep>(*x.session, LockstepConfig{kInput, 4, 30});
            CHECK(x.ls->valid());
            if (!x.ls->valid()) std::fprintf(stderr, "lockstep: %s\n", x.ls->error().c_str());
            x.sim = std::make_unique<Sim>(x.ls->slot_count());
        }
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
            if (x.ls->needs_input()) {
                std::vector<uint8_t> in(x.ls->local_count() * kInput);
                for (size_t l = 0; l < x.ls->local_count(); ++l)
                    press(x.session->member(), static_cast<uint8_t>(l), x.ls->input_tick(), in.data() + l * kInput);
                CHECK(x.ls->submit(in.data()));
            }
            std::vector<uint8_t> all;
            while (x.ls->advance(all)) {
                const uint32_t t = x.ls->tick() - 1;
                x.sim->step(all);
                if (static_cast<int>(t) == x.corrupt_at) x.sim->x[0] += 1;
                x.hashes.push_back(x.sim->hash());
                if (x.ls->checksum_due(t)) x.ls->report_checksum(t, x.sim->hash());
            }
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

}  // namespace

int main() {
    for (uint64_t seed : {1ull, 2ull, 3ull}) test_in_sync(seed);
    test_desync();
    test_leave();
    test_dedicated();
    return finish("net_lockstep");
}
