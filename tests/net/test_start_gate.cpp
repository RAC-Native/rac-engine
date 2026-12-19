// rac/net/start_gate.h on a bad simulated network: after a lobby's start the gate opens on every machine once the host and
// every guest are there, not before; the missing members are the same everywhere; one that leaves is not waited for; one that
// never arrives holds the others only until the limit and is then named; the limit never opens it before the host is there;
// a newcomer that leaves
// changes nothing; a host alone; a Hello without the capability is refused.
#include <rac/net/start_gate.h>

#include <memory>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;

SessionConfig config(const std::string& name, uint64_t seed, bool gate = true) {
    SessionConfig c;
    c.endpoint.hello.game_id = 4;
    c.endpoint.hello.build = "gate-test";
    if (gate) c.endpoint.hello.capabilities = {{kCapabilityStartGate, 1, true}};
    c.endpoint.seed = seed;
    c.local_names = {name};
    c.drop_in = true;
    c.max_players = 5;
    return c;
}

struct World {
    LoopbackNetwork net;
    uint64_t now = 1'000'000;
    std::vector<std::unique_ptr<Session>> s;
    std::vector<std::unique_ptr<StartGate>> g;
    uint64_t limit = 0;

    World(uint64_t seed, size_t guests, uint64_t limit_us, bool host_plays = true) : net(seed), limit(limit_us) {
        LinkConditions bad;
        bad.loss = 0.1;
        bad.latency_us = 40'000;
        bad.jitter_us = 20'000;
        net.set_conditions(bad);
        SessionConfig hc = config("H", 1);
        if (!host_plays) hc.local_names.clear();
        s.push_back(Session::host(net.create(), hc));
        const Address at = s[0]->endpoint().transport().local_address();
        for (size_t i = 1; i <= guests; ++i) s.push_back(Session::join(net.create(), config("G", 1 + i), at, now));
        frames(120);
        for (auto& x : s) x->set_ready(true);
        frames(60);
        CHECK(s[0]->start(9));
        g.resize(s.size());
        frames(120);
        for (auto& x : g) CHECK(x && x->valid());
    }
    void frames(int n) {
        for (int i = 0; i < n; ++i) {
            now += kStep;
            net.set_time(now);
            for (size_t k = 0; k < s.size(); ++k) {
                s[k]->update(now);
                SessionEvent e;
                while (s[k]->poll(e)) {
                    if (e.kind == SessionEvent::Kind::kStarted) g[k] = std::make_unique<StartGate>(*s[k], StartGateConfig{limit});
                    else if (k < g.size() && g[k]) g[k]->on_event(e);
                }
                if (k < g.size() && g[k]) g[k]->update(now);
            }
        }
    }
    bool all_open() const {
        for (const auto& x : g)
            if (!x->open()) return false;
        return true;
    }
    bool any_open() const {
        for (const auto& x : g)
            if (x->open()) return true;
        return false;
    }
};

void test_all_arrive() {
    World w(3, 2, 0);
    w.frames(300);
    CHECK(!w.any_open() && w.g[0]->missing().size() == 3 && w.g[2]->missing().size() == 3);
    w.g[2]->here();
    w.frames(60);
    CHECK(!w.any_open());
    for (auto& x : w.g) CHECK((x->missing() == std::vector<uint8_t>{0, w.s[1]->member()}));
    w.g[0]->here();
    w.frames(60);
    CHECK(!w.any_open() && w.g[1]->missing() == std::vector<uint8_t>{w.s[1]->member()});
    w.g[1]->here();
    w.frames(60);
    CHECK(w.all_open());
    for (auto& x : w.g) CHECK(x->missing().empty());
}

void test_one_leaves() {
    World w(4, 2, 0);
    w.g[0]->here();
    w.g[1]->here();
    w.frames(60);
    CHECK(!w.any_open());
    w.s[2]->leave(w.now);
    w.frames(60);
    CHECK(w.g[0]->open() && w.g[1]->open() && w.g[1]->missing().empty());
}

void test_limit() {
    World w(5, 2, 2'000'000);
    w.g[1]->here();
    w.frames(240);  // (4 s: past the limit, the host itself not there)
    CHECK(!w.any_open());
    w.g[0]->here();
    w.frames(60);
    CHECK(w.g[0]->open() && w.g[1]->open() && w.g[2]->open());
    for (auto& x : w.g) CHECK(x->missing() == std::vector<uint8_t>{w.s[2]->member()});
}

void test_newcomer_leaves() {
    // one that joined the running game and left again was not of the start: the time limit goes on as if it had not come
    World w(8, 1, 4'000'000);
    w.s.push_back(Session::join(w.net.create(), config("N", 9), w.s[0]->endpoint().transport().local_address(), w.now));
    w.g.resize(3);
    w.frames(120);
    CHECK(w.s[2]->member() != kNoMember);
    w.s[2]->leave(w.now);
    w.frames(60);
    w.g[0]->here();
    w.frames(120);  // (2 s)
    CHECK(!w.g[0]->open() && w.g[0]->missing() == std::vector<uint8_t>{w.s[1]->member()});
    w.frames(180);
    CHECK(w.g[0]->open() && w.g[1]->open());
}

void test_alone() {
    World w(6, 0, 0);
    w.frames(10);
    CHECK(!w.g[0]->open());
    w.g[0]->here();
    w.frames(1);
    CHECK(w.g[0]->open());
    World d(9, 1, 0, false);  // (a host with no player)
    d.g[1]->here();
    d.frames(60);
    CHECK(!d.any_open());
    d.g[0]->here();
    d.frames(60);
    CHECK(d.all_open());
    LoopbackNetwork net(7);
    auto s = Session::host(net.create(), config("H", 1, false));
    StartGate g(*s, {});
    CHECK(!g.valid());
}

}  // namespace

int main() {
    test_all_arrive();
    test_one_leaves();
    test_limit();
    test_newcomer_leaves();
    test_alone();
    return finish("net_start_gate");
}
