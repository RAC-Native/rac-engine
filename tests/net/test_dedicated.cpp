// rac/net/dedicated.h on the simulated network: a dedicated host opens a lobby, two guests join and get ready, the game
// starts after the delay (not before, not with fewer than the minimum), both guests run lockstep through it and see the same
// inputs every tick, and when both leave the host opens a fresh lobby that a new guest can join.
#include <rac/net/dedicated.h>

#include <algorithm>
#include <cstring>
#include <memory>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;
constexpr size_t kInput = 2;

Hello hello() {
    Hello h;
    h.game_id = 4;
    h.build = "dedicated-test";
    h.capabilities = {{kCapabilityLockstep, 1, true}, {"sim:toy-1", 1, true}};
    return h;
}

SessionConfig guest(std::string name, uint64_t seed) {
    SessionConfig c;
    c.endpoint.hello = hello();
    c.endpoint.seed = seed;
    c.local_names = {std::move(name)};
    return c;
}

struct Guest {
    std::unique_ptr<Session> session;
    std::unique_ptr<Lockstep> ls;
    std::vector<std::vector<uint8_t>> ticks;
};

void test_dedicated_host() {
    LoopbackNetwork net(41);
    net.set_conditions({20'000, 10'000, 0.05, 0.0});
    uint64_t now = 1'000'000;
    DedicatedConfig dc;
    dc.session.endpoint.hello = hello();
    dc.session.endpoint.seed = 1;
    dc.session.max_players = 4;
    dc.lockstep.input_size = kInput;
    dc.lockstep.delay = 3;
    dc.min_players = 2;
    dc.start_delay_us = 500'000;
    dc.seed = 7;
    int opened = 0;
    dc.open = [&] {
        ++opened;
        return net.create();
    };
    DedicatedHost host(dc);
    CHECK(host.state() == DedicatedHost::State::kLobby && opened == 1);
    std::vector<std::string> log;
    std::vector<Guest*> guests;
    auto frame = [&] {
        now += kStep;
        net.set_time(now);
        host.update(now);
        std::string line;
        while (host.poll_log(line)) log.push_back(line);
        for (Guest* g : guests) {
            if (!g->session) continue;
            if (!g->ls) {
                g->session->update(now);
                SessionEvent e;
                while (g->session->poll(e))
                    if (e.kind == SessionEvent::Kind::kStarted) {
                        LockstepConfig lc;
                        lc.input_size = kInput;
                        lc.delay = 3;
                        g->ls = std::make_unique<Lockstep>(*g->session, lc);
                        CHECK(g->ls->valid());
                    }
                continue;
            }
            g->ls->update(now);
            SessionEvent e;
            while (g->ls->poll(e)) {}
            while (g->ls->needs_input()) {
                const uint8_t in[kInput] = {g->session->member(), static_cast<uint8_t>(g->ls->input_tick())};
                g->ls->submit(in);
            }
            std::vector<uint8_t> all;
            while (g->ls->advance(all)) g->ticks.push_back(all);
        }
    };
    const Address at = host.session()->endpoint().transport().local_address();
    Guest a, b;
    a.session = Session::join(net.create(), guest("Ratchet", 2), at, now);
    guests = {&a};
    for (int i = 0; i < 30; ++i) frame();
    a.session->set_ready(true);
    for (int i = 0; i < 120; ++i) frame();
    CHECK(host.state() == DedicatedHost::State::kLobby);  // (one player: below the minimum)

    b.session = Session::join(net.create(), guest("Clank", 3), at, now);
    guests = {&a, &b};
    for (int i = 0; i < 30; ++i) frame();
    b.session->set_ready(true);
    for (int i = 0; i < 15; ++i) frame();
    CHECK(host.state() == DedicatedHost::State::kLobby);  // (the delay)
    for (int i = 0; i < 60; ++i) frame();
    CHECK(host.state() == DedicatedHost::State::kRunning && host.games() == 1);

    for (int i = 0; i < 600 && (a.ticks.size() < 200 || b.ticks.size() < 200); ++i) frame();
    CHECK(a.ticks.size() >= 200 && b.ticks.size() >= 200);
    const size_t n = std::min(a.ticks.size(), b.ticks.size());
    bool same = true;
    for (size_t t = 0; t < n; ++t) same = same && a.ticks[t] == b.ticks[t];
    CHECK(same);
    // the inputs are the players': tick t (past the delay) holds each slot's member and t
    if (n > 10) {
        const auto& t10 = a.ticks[10];
        CHECK(t10.size() == 2 * kInput && t10[1] == 10 && t10[3] == 10);
    }

    // both leave: a fresh lobby
    a.session->leave(now);
    b.session->leave(now);
    for (int i = 0; i < 400 && host.state() != DedicatedHost::State::kLobby; ++i) frame();
    guests.clear();
    CHECK(host.state() == DedicatedHost::State::kLobby && opened == 2);
    Guest c;
    c.session = Session::join(net.create(), guest("Qwark", 4), host.session()->endpoint().transport().local_address(), now);
    guests = {&c};
    for (int i = 0; i < 30; ++i) frame();
    CHECK(c.session->member() != kNoMember && host.session()->roster().players.size() == 1);
    bool started_logged = false;
    for (const auto& l : log) started_logged = started_logged || l.rfind("game 1 started", 0) == 0;
    CHECK(started_logged);
}

}  // namespace

int main() {
    test_dedicated_host();
    return finish("net_dedicated");
}
