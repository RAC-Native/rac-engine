// rac/net/presence.h: the session's directory of who is where (online.md 9.21 item 4). Four machines set their entries
// (room, level, state, a few bytes of their own) over a bad simulated network: every machine's table is the same, one
// entry per member, each as its member last set it; a move reaches everyone; a member that leaves is taken out; a member
// that drops in gets the table at once and its own entry reaches the others; Presence beside a Lockstep (its messages
// passed on). A guest's entry for another member is refused.
#include <rac/net/lockstep.h>
#include <rac/net/presence.h>

#include <memory>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;

SessionConfig config(std::vector<std::string> names, uint64_t seed, bool presence = true, bool drop_in = true) {
    SessionConfig c;
    c.endpoint.hello.game_id = 4;
    c.endpoint.hello.build = "presence-test";
    c.endpoint.hello.capabilities = {{kCapabilityLockstep, 1, true}};
    if (presence) c.endpoint.hello.capabilities.push_back({kCapabilityPresence, 1, true});
    c.endpoint.seed = seed;
    c.local_names = std::move(names);
    c.drop_in = drop_in;
    c.max_players = 5;
    return c;
}

struct Machine {
    std::unique_ptr<Session> session;
    std::unique_ptr<Lockstep> ls;
    std::unique_ptr<Presence> p;
    bool on = true;
};

struct World {
    LoopbackNetwork net;
    uint64_t now = 1'000'000;
    std::vector<Machine> m;
    explicit World(uint64_t seed) : net(seed) {}

    void lobby(size_t guests, bool with_lockstep = false) {
        m.resize(1 + guests);
        m[0].session = Session::host(net.create(), config({"H"}, 1));
        const Address at = m[0].session->endpoint().transport().local_address();
        for (size_t g = 1; g <= guests; ++g) m[g].session = Session::join(net.create(), config({"G" + std::to_string(g)}, 1 + g), at, now);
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
        x.p = std::make_unique<Presence>(*x.session);
        CHECK(x.p->valid());
    }
    void step_sessions() {
        now += kStep;
        net.set_time(now);
        for (auto& x : m) {
            if (!x.session) continue;
            x.session->update(now);
            SessionEvent e;
            while (x.session->poll(e)) {
            }
        }
    }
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
        }
    }
    void settle(int frames) {
        for (int f = 0; f < frames; ++f) frame();
    }
    // every machine on: the same table, version and entries as each member set them (`want`, by member)
    void check_tables(const std::vector<PresenceEntry>& want) {
        for (auto& x : m) {
            if (!x.on) continue;
            CHECK(x.p->table() == want);
            CHECK(x.p->version() == m[0].p->version());
            CHECK(x.p->stats().refused == 0);
        }
    }
};

PresenceEntry entry(uint8_t member, uint8_t room, int32_t level, uint8_t state, std::vector<uint8_t> info = {}) {
    PresenceEntry e;
    e.member = member;
    e.room = room;
    e.level = level;
    e.state = state;
    e.info = std::move(info);
    return e;
}

void test_directory(uint64_t seed, bool with_lockstep) {
    World w(seed);
    w.lobby(3, with_lockstep);
    w.net.set_conditions({30'000, 20'000, 0.1, 0.05});
    // everyone on Veldin first (the start), then apart
    for (auto& x : w.m) x.p->set(0, 0, 1);
    w.settle(200);
    w.check_tables({entry(0, 0, 0, 1), entry(1, 0, 0, 1), entry(2, 0, 0, 1), entry(3, 0, 0, 1)});
    // apart: 0 and 2 in room 1 on Novalis, 1 alone on Aridia (in a scene, its own bytes), 3 loading; several sets in a
    // frame or in a row: the last counts
    w.m[0].p->set(1, 1, 1);
    w.m[2].p->set(1, 1, 1);
    w.m[1].p->set(0, 4, 3, {'a', 'r', 'i'});
    w.m[3].p->set(0, 2, 2);
    w.frame();
    w.m[3].p->set(0, 2, 1);
    w.settle(200);
    const auto want = std::vector<PresenceEntry>{entry(0, 1, 1, 1), entry(1, 0, 4, 3, {'a', 'r', 'i'}), entry(2, 1, 1, 1),
                                                 entry(3, 0, 2, 1)};
    w.check_tables(want);
    const uint32_t v = w.m[0].p->version();
    // the same entry again: no change, no message
    const uint64_t sent = w.m[1].p->stats().sets_sent;
    w.m[1].p->set(0, 4, 3, {'a', 'r', 'i'});
    w.settle(60);
    CHECK(w.m[1].p->stats().sets_sent == sent);
    CHECK(w.m[0].p->version() == v);
    // a member leaves: taken out of every table
    w.m[3].session->leave(w.now);
    w.m[3].on = false;
    w.settle(400);
    w.check_tables({want[0], want[1], want[2]});
    CHECK(w.m[1].p->find(3) == nullptr && w.m[1].p->find(2) != nullptr && w.m[1].p->find(2)->level == 1);
}

void test_late_member(uint64_t seed) {
    World w(seed);
    w.lobby(2);
    w.net.set_conditions({20'000, 10'000, 0.05, 0.02});
    w.m[0].p->set(0, 3, 1);
    w.m[1].p->set(2, 5, 1);
    w.m[2].p->set(2, 5, 1);
    w.settle(200);
    w.m.emplace_back();
    Machine& c = w.m.back();
    const Address at = w.m[0].session->endpoint().transport().local_address();
    c.session = Session::join(w.net.create(), config({"C"}, 9), at, w.now);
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
    for (int f = 0; f < 600 && c.p->table().size() < 3; ++f) w.frame();
    // the table before it set anything: the others' entries
    CHECK(c.p->table() == (std::vector<PresenceEntry>{entry(0, 0, 3, 1), entry(1, 2, 5, 1), entry(2, 2, 5, 1)}));
    c.p->set(0, 3, 4);
    w.settle(300);
    w.check_tables({entry(0, 0, 3, 1), entry(1, 2, 5, 1), entry(2, 2, 5, 1), entry(c.session->member(), 0, 3, 4)});
}

void test_refused() {
    // a guest's set naming another member is refused by the host (a broken or hostile peer)
    World w(31);
    w.lobby(1);
    std::vector<uint8_t> body = {0 /* member: the host's */, 0, 1, 0, 0, 0, 1, 0};
    CHECK(w.m[1].session->send(kHostMember, Channel::kReliable, 28, body.data(), body.size()));
    w.settle(60);
    CHECK(w.m[0].p->stats().refused == 1);
    CHECK(w.m[0].p->table().empty());
}

// the table, asked for again and again: the first ask answered at once, then one a second
void test_asks() {
    World w(3);
    w.lobby(1);
    w.settle(60);
    const uint64_t before = w.m[0].p->stats().tables_sent;
    for (int f = 0; f < 180; ++f) {
        for (int i = 0; i < 20; ++i) w.m[1].session->send(kHostMember, Channel::kReliable, 30, nullptr, 0);
        w.frame();
    }
    const uint64_t sent = w.m[0].p->stats().tables_sent - before;
    CHECK(sent >= 2 && sent <= 4);
}

void test_needs_capability() {
    LoopbackNetwork net(1);
    auto s = Session::host(net.create(), config({"H"}, 1, false));
    Presence p(*s);
    CHECK(!p.valid());
}

}  // namespace

int main() {
    test_needs_capability();
    test_asks();
    test_refused();
    test_directory(41, false);
    test_directory(42, false);
    test_directory(43, true);
    test_late_member(51);
    return finish("net_presence");
}
