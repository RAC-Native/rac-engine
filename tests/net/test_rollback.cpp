// rac/net/rollback.h: the toy simulation of test_lockstep on three machines (four players) with rollback over a bad
// simulated network. Each machine steps ahead of its confirmations with predicted inputs, goes back when a prediction was
// wrong, and must end with, at every confirmed tick, the state of a single-machine run fed every player's real inputs. A
// machine whose sim goes wrong is still found by the checksums; a member who leaves does not stop the others.
#include <rac/net/rollback.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;
constexpr size_t kInput = 4;

struct Sim {
    std::vector<int32_t> x, y, hp;
    uint64_t rng = 0x5eed;
    explicit Sim(size_t slots) : x(slots, 0), y(slots, 0), hp(slots, 100) {}
    void step(const uint8_t* in) {
        const size_t n = x.size();
        for (size_t s = 0; s < n; ++s) {
            const uint8_t* p = in + s * kInput;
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

// the game side: the sim plus its tick, saved and loaded whole; the hash after each tick (the last stepping's wins)
struct ToyGame final : RollbackGame {
    Sim sim;
    uint32_t tick = 0;
    int corrupt_at = -1;
    std::vector<uint64_t> after;  // by tick
    uint64_t loads = 0;
    explicit ToyGame(size_t slots) : sim(slots) {}
    void save(std::vector<uint8_t>& out) override {
        out.clear();
        auto put = [&](const void* p, size_t n) {
            const auto* b = static_cast<const uint8_t*>(p);
            out.insert(out.end(), b, b + n);
        };
        put(sim.x.data(), sim.x.size() * 4);
        put(sim.y.data(), sim.y.size() * 4);
        put(sim.hp.data(), sim.hp.size() * 4);
        put(&sim.rng, 8);
        put(&tick, 4);
    }
    void load(const std::vector<uint8_t>& in) override {
        const uint8_t* p = in.data();
        auto get = [&](void* d, size_t n) {
            std::memcpy(d, p, n);
            p += n;
        };
        get(sim.x.data(), sim.x.size() * 4);
        get(sim.y.data(), sim.y.size() * 4);
        get(sim.hp.data(), sim.hp.size() * 4);
        get(&sim.rng, 8);
        get(&tick, 4);
        ++loads;
    }
    void step(const uint8_t* inputs) override {
        sim.step(inputs);
        if (static_cast<int>(tick) == corrupt_at) sim.x[0] += 1;  // (a sim that goes wrong: every time it steps that tick)
        if (after.size() <= tick) after.resize(tick + 1);
        after[tick] = sim.hash();
        ++tick;
    }
    uint64_t hash() override { return sim.hash(); }
};

// what a player presses: held for 6 ticks at a time (so predictions are often right, and sometimes not)
void press(uint8_t member, uint8_t local, uint32_t tick, uint8_t* out) {
    uint64_t z = (static_cast<uint64_t>(member) << 40) ^ (static_cast<uint64_t>(local) << 32) ^ (tick / 6);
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
    c.endpoint.hello.build = "rollback-test";
    c.endpoint.hello.capabilities = {{kCapabilityLockstep, 1, true}, {"sim:toy-1", 1, true}};
    c.endpoint.seed = seed;
    c.local_names = std::move(names);
    return c;
}

struct Machine {
    std::unique_ptr<Session> session;
    std::unique_ptr<ToyGame> game;
    std::unique_ptr<Rollback> rb;
    bool alive = true;
    uint32_t max_ahead = 0;  // the most ticks simulated past the confirmations
    std::vector<std::pair<uint32_t, uint8_t>> desyncs;
};

struct World {
    LoopbackNetwork net;
    uint64_t now = 1'000'000;
    std::vector<Machine> m;
    explicit World(uint64_t seed) : net(seed) {}
    void step_sessions() {
        now += kStep;
        net.set_time(now);
        for (auto& x : m) {
            x.session->update(now);
            SessionEvent e;
            while (x.session->poll(e)) {}
        }
    }
    void lobby(RollbackConfig rc) {
        m.resize(3);
        m[0].session = Session::host(net.create(), config({"H"}, 1));
        const Address at = m[0].session->endpoint().transport().local_address();
        m[1].session = Session::join(net.create(), config({"A0", "A1"}, 2), at, now);
        m[2].session = Session::join(net.create(), config({"B"}, 3), at, now);
        for (int i = 0; i < 40; ++i) step_sessions();
        for (auto& x : m) x.session->set_ready(true);
        for (int i = 0; i < 40; ++i) step_sessions();
        CHECK(m[0].session->start(7));
        for (int i = 0; i < 40; ++i) step_sessions();
        for (auto& x : m) {
            x.game = std::make_unique<ToyGame>(x.session->roster().players.size());
            x.rb = std::make_unique<Rollback>(*x.session, *x.game, rc);
            CHECK(x.rb->valid());
            if (!x.rb->valid()) std::fprintf(stderr, "rollback: %s\n", x.rb->error().c_str());
        }
    }
    void frame() {
        now += kStep;
        net.set_time(now);
        for (auto& x : m) {
            if (!x.alive) continue;
            x.rb->update(now);
            SessionEvent e;
            while (x.rb->poll(e)) {}
            while (x.rb->needs_input()) {
                std::vector<uint8_t> in(x.rb->local_count() * kInput);
                for (size_t l = 0; l < x.rb->local_count(); ++l)
                    press(x.session->member(), static_cast<uint8_t>(l), x.rb->input_tick(), in.data() + l * kInput);
                CHECK(x.rb->submit(in.data()));
            }
            x.rb->advance();
            if (x.rb->tick() > x.rb->confirmed()) x.max_ahead = std::max(x.max_ahead, x.rb->tick() - x.rb->confirmed());
            uint32_t dt;
            uint8_t dm;
            while (x.rb->poll_desync(dt, dm)) x.desyncs.push_back({dt, dm});
        }
    }
    uint32_t min_confirmed() const {
        uint32_t n = UINT32_MAX;
        for (const auto& x : m)
            if (x.alive) n = std::min(n, std::min(x.rb->confirmed(), x.rb->tick()));
        return n;
    }
};

std::vector<uint64_t> reference(const Roster& r, uint32_t delay, size_t ticks, uint32_t leave_member = 0xff,
                                uint32_t leave_from = UINT32_MAX) {
    Sim sim(r.players.size());
    std::vector<uint64_t> out;
    for (uint32_t t = 0; t < ticks; ++t) {
        std::vector<uint8_t> in(r.players.size() * kInput, 0);
        if (t >= delay)
            for (const SessionPlayer& p : r.players)
                if (!(p.member == leave_member && t >= leave_from)) press(p.member, p.local_index, t, in.data() + p.slot * kInput);
        sim.step(in.data());
        out.push_back(sim.hash());
    }
    return out;
}

bool matches(const ToyGame& g, const std::vector<uint64_t>& ref, size_t ticks) {
    if (g.after.size() < ticks) return false;
    for (size_t t = 0; t < ticks; ++t)
        if (g.after[t] != ref[t]) return false;
    return true;
}

// returns the ticks resimulated on all three machines (each a tick shown wrong for a frame before it was corrected)
uint64_t test_in_sync(uint64_t seed, uint32_t delay, bool early = true) {
    World w(seed);
    RollbackConfig rc;
    rc.input_size = kInput;
    rc.forward_early = early;
    rc.delay = delay;
    rc.max_prediction = 8;
    rc.checksum_interval = 30;
    w.lobby(rc);
    w.net.set_conditions({30'000, 20'000, 0.1, 0.05});
    for (int f = 0; f < 4000 && w.min_confirmed() < 600; ++f) w.frame();
    CHECK(w.min_confirmed() >= 600);
    const auto ref = reference(w.m[0].session->roster(), delay, 600);
    uint64_t rollbacks = 0;
    for (auto& x : w.m) {
        CHECK(matches(*x.game, ref, 600));
        CHECK(x.desyncs.empty());
        CHECK(x.max_ahead > 0 && x.max_ahead <= rc.max_prediction);
        rollbacks += x.rb->stats().rollbacks;
        CHECK(x.rb->stats().deepest <= rc.max_prediction);
    }
    uint64_t resim = 0;
    for (auto& x : w.m) resim += x.rb->stats().resimulated;
    std::printf("early %d, seed %llu, delay %u: rollbacks %llu (host %llu), resimulated %llu, deepest %u, ahead at most %u\n",
                early ? 1 : 0, static_cast<unsigned long long>(seed), delay, static_cast<unsigned long long>(rollbacks),
                static_cast<unsigned long long>(w.m[0].rb->stats().rollbacks),
                static_cast<unsigned long long>(w.m[1].rb->stats().resimulated + w.m[2].rb->stats().resimulated),
                std::max(w.m[1].rb->stats().deepest, w.m[2].rb->stats().deepest), std::max(w.m[1].max_ahead, w.m[2].max_ahead));
    CHECK(rollbacks > 0);  // (the network and the changing inputs made some predictions wrong)
    // guests predict more than the host (their confirmations take a whole round trip)
    CHECK(w.m[1].rb->stats().predicted > 0 && w.m[2].rb->stats().predicted > 0);
    return resim;
}

void test_desync() {
    World w(51);
    RollbackConfig rc;
    rc.input_size = kInput;
    rc.delay = 1;
    rc.checksum_interval = 30;
    w.lobby(rc);
    w.net.set_conditions({20'000, 10'000, 0.05, 0.0});
    w.m[2].game->corrupt_at = 200;
    for (int f = 0; f < 3000 && w.min_confirmed() < 300; ++f) w.frame();
    const uint8_t b = w.m[2].session->member();
    for (auto& x : w.m) {
        bool found = false;
        for (auto& [t, mem] : x.desyncs) found = found || (t == 210 && mem == b);
        CHECK(found);
    }
}

void test_leave() {
    World w(61);
    RollbackConfig rc;
    rc.input_size = kInput;
    rc.delay = 1;
    w.lobby(rc);
    w.net.set_conditions({20'000, 10'000, 0.05, 0.0});
    for (int f = 0; f < 3000 && w.min_confirmed() < 200; ++f) w.frame();
    const Roster before = w.m[0].session->roster();  // (the table without B comes next)
    w.m[2].session->leave(w.now);
    w.m[2].alive = false;
    for (int f = 0; f < 4000 && w.min_confirmed() < 500; ++f) w.frame();
    CHECK(w.min_confirmed() >= 500);
    // both agree on every tick, and up to 200 they match the reference with everyone in
    const auto ref = reference(before, 1, 200);
    for (int k : {0, 1}) CHECK(matches(*w.m[k].game, ref, 200));
    bool same = w.m[0].game->after.size() >= 500 && w.m[1].game->after.size() >= 500;
    for (size_t t = 0; t < 500 && same; ++t) same = w.m[0].game->after[t] == w.m[1].game->after[t];
    CHECK(same);
}

// Machines whose clocks run at different speeds (a guest 4% fast, one 4% slow): each runs its own frames by its own
// clock. Without time sync the fast one runs into the prediction window and stalls there while the slow one falls behind;
// with Rollback::steps they stay on the session's clock. Either way every confirmed tick is right.
struct Drift {
    uint64_t stalls_fast = 0;
    uint32_t spread = 0;  // the most ticks between two machines, measured over the last 300 frames
    bool right = false;
};

Drift run_drift(bool sync) {
    World w(71);
    RollbackConfig rc;
    rc.input_size = kInput;
    rc.delay = 1;
    rc.max_prediction = 8;
    w.lobby(rc);
    w.net.set_conditions({20'000, 5'000, 0.02, 0.0});
    const double rate[3] = {1.0, 1.04, 0.96};
    double acc[3] = {0, 0, 0}, local[3] = {0, 0, 0};
    const uint64_t t0 = w.now;
    Drift d;
    for (int f = 0; f < 2400; ++f) {
        w.now += kStep;
        w.net.set_time(w.now);
        for (size_t k = 0; k < 3; ++k) {
            auto& x = w.m[k];
            acc[k] += rate[k];
            while (acc[k] >= 1.0) {  // (a frame of this machine, by its own clock)
                acc[k] -= 1.0;
                local[k] += static_cast<double>(kStep);
                const uint64_t now = t0 + static_cast<uint64_t>(local[k]);
                x.rb->update(now);
                SessionEvent e;
                while (x.rb->poll(e)) {}
                while (x.rb->needs_input()) {
                    std::vector<uint8_t> in(x.rb->local_count() * kInput);
                    for (size_t l = 0; l < x.rb->local_count(); ++l)
                        press(x.session->member(), static_cast<uint8_t>(l), x.rb->input_tick(), in.data() + l * kInput);
                    x.rb->submit(in.data());
                }
                for (int n = sync ? x.rb->steps(now) : 1; n > 0; --n) {
                    x.rb->advance();
                    while (x.rb->needs_input()) {  // (a second step's input)
                        std::vector<uint8_t> in(x.rb->local_count() * kInput);
                        for (size_t l = 0; l < x.rb->local_count(); ++l)
                            press(x.session->member(), static_cast<uint8_t>(l), x.rb->input_tick(), in.data() + l * kInput);
                        x.rb->submit(in.data());
                    }
                }
            }
        }
        if (f >= 2100) {
            uint32_t lo = UINT32_MAX, hi = 0;
            for (auto& x : w.m) {
                lo = std::min(lo, x.rb->tick());
                hi = std::max(hi, x.rb->tick());
            }
            d.spread = std::max(d.spread, hi - lo);
        }
    }
    d.stalls_fast = w.m[1].rb->stats().stalls;
    const uint32_t n = std::min(500u, w.min_confirmed());
    const auto ref = reference(w.m[0].session->roster(), 1, n);
    d.right = n >= 500;
    for (auto& x : w.m) d.right = d.right && matches(*x.game, ref, n);
    return d;
}

void test_time_sync() {
    const Drift off = run_drift(false), on = run_drift(true);
    std::printf("time sync off: fast guest stalled %llu times, ticks apart up to %u; on: %llu, %u\n",
                static_cast<unsigned long long>(off.stalls_fast), off.spread, static_cast<unsigned long long>(on.stalls_fast),
                on.spread);
    CHECK(off.right && on.right);
    CHECK(on.stalls_fast * 3 < off.stalls_fast);
    CHECK(on.spread <= 5 && on.spread < off.spread);
}

}  // namespace

int main() {
    // the host forwarding records early: fewer ticks shown wrong, the same results
    uint64_t with = 0, without = 0;
    for (uint64_t seed : {1u, 2u, 3u}) {
        with += test_in_sync(seed, 1, true);
        without += test_in_sync(seed, 1, false);
    }
    std::printf("ticks resimulated: %llu with early records, %llu without\n", static_cast<unsigned long long>(with),
                static_cast<unsigned long long>(without));
    CHECK(with < without);
    test_in_sync(4, 0);
    test_in_sync(5, 2);
    test_desync();
    test_leave();
    test_time_sync();
    return finish("net_rollback");
}
