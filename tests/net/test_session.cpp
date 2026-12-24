// rac/net/session.h on the simulated network: joining, slots, local players, the table the same everywhere, ready and
// start, settings, messages between members (direct and relayed), leaving, a full session, a running one, the host gone.
#include <rac/net/session.h>
#include <rac/net/wire.h>

#include <cstring>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;
constexpr uint32_t kType = kFirstGameMessageType;

SessionConfig config(std::vector<std::string> names, uint64_t seed, uint8_t max_players = 4) {
    SessionConfig c;
    c.endpoint.hello.game_id = 4;
    c.endpoint.hello.build = "session-test";
    c.endpoint.seed = seed;
    c.local_names = std::move(names);
    c.max_players = max_players;
    return c;
}

struct World {
    LoopbackNetwork net{7};
    uint64_t now = 1'000'000;
    std::vector<Session*> all;
    std::vector<std::vector<SessionEvent>> got;
    void add(Session* s) {
        all.push_back(s);
        got.emplace_back();
    }
    void step(int n = 1) {
        for (int i = 0; i < n; ++i) {
            now += kStep;
            net.set_time(now);
            for (size_t k = 0; k < all.size(); ++k) {
                if (!all[k]) continue;
                all[k]->update(now);
                SessionEvent e;
                while (all[k]->poll(e)) got[k].push_back(std::move(e));
            }
        }
    }
    std::vector<SessionEvent> take(size_t k) {
        auto r = std::move(got[k]);
        got[k].clear();
        return r;
    }
};

size_t count(const std::vector<SessionEvent>& v, SessionEvent::Kind k) {
    size_t n = 0;
    for (const auto& e : v) n += e.kind == k;
    return n;
}

bool ended_by(const std::vector<SessionEvent>& v, Reason r) {
    for (const auto& e : v)
        if (e.kind == SessionEvent::Kind::kEnded) return e.reason == r;
    return false;
}

bool same_roster(const Roster& a, const Roster& b) {
    if (a.revision != b.revision || a.phase != b.phase || a.settings != b.settings || a.players.size() != b.players.size())
        return false;
    for (size_t i = 0; i < a.players.size(); ++i) {
        const auto &x = a.players[i], &y = b.players[i];
        if (x.slot != y.slot || x.member != y.member || x.local_index != y.local_index || x.ready != y.ready ||
            x.name != y.name || x.look != y.look)
            return false;
    }
    return true;
}

void test_lobby() {
    World w;
    auto host = Session::host(w.net.create(), config({"Ratchet"}, 1));
    CHECK(host->valid() && host->member() == kHostMember);
    const Address at = host->endpoint().transport().local_address();
    auto a = Session::join(w.net.create(), config({"Clank", "Qwark"}, 2), at, w.now);  // two on one couch
    auto b = Session::join(w.net.create(), config({"Nefarious"}, 3), at, w.now);
    w.add(host.get());
    w.add(a.get());
    w.add(b.get());
    w.step(20);
    CHECK(a->member() != kNoMember && b->member() != kNoMember && a->member() != b->member());
    CHECK(count(w.take(1), SessionEvent::Kind::kJoined) == 1);
    CHECK(host->roster().players.size() == 4);
    CHECK(same_roster(host->roster(), a->roster()) && same_roster(host->roster(), b->roster()));
    const auto mine_now = a->roster().of_member(a->member());
    CHECK(mine_now.size() == 2 && mine_now[0]->name == "Clank" && mine_now[1]->name == "Qwark");
    const uint8_t clank_slot = mine_now.empty() ? 0xff : mine_now[0]->slot;  // (pointers into the table: not kept)
    // every slot once, 0 .. 3
    for (uint8_t s = 0; s < 4 && s < host->roster().players.size(); ++s) CHECK(host->roster().players[s].slot == s);

    // a fifth player: full (the session's max is 4)
    auto c = Session::join(w.net.create(), config({"Skidd"}, 4), at, w.now);
    w.add(c.get());
    w.step(30);
    CHECK(c->ended());
    CHECK(ended_by(w.take(3), Reason::kSessionFull));  // (told why, not just closed)
    CHECK(host->roster().players.size() == 4);

    // settings, ready, start
    CHECK(host->set_settings({1, 2, 3}));
    CHECK(!host->start(99));  // (nobody ready)
    host->set_ready(true);
    a->set_ready(true);
    w.step(10);
    CHECK(!host->start(99));  // (b is not)
    b->set_ready(true);
    w.step(10);
    CHECK(host->start(0x1234));
    w.step(10);
    for (size_t k : {size_t(1), size_t(2)}) {
        auto ev = w.take(k);
        bool started = false;
        for (const auto& e : ev)
            if (e.kind == SessionEvent::Kind::kStarted) started = e.seed == 0x1234;
        CHECK(started);
    }
    CHECK(a->roster().phase == Roster::Phase::kRunning && a->roster().settings == std::vector<uint8_t>({1, 2, 3}));
    CHECK(same_roster(host->roster(), a->roster()) && same_roster(host->roster(), b->roster()));
    // the slots did not move while readiness changed
    CHECK(a->roster().of_member(a->member())[0]->slot == clank_slot);

    // a running session takes nobody
    auto late = Session::join(w.net.create(), config({"Late"}, 5), at, w.now);
    w.add(late.get());
    w.step(30);
    CHECK(late->ended() && late->member() == kNoMember);
    CHECK(ended_by(w.take(4), Reason::kSessionRunning));

    // messages: host -> a, a -> host, a -> b (relayed), b -> all (relayed + host)
    for (size_t k = 0; k < w.got.size(); ++k) w.take(k);
    const uint32_t v1 = 1, v2 = 2, v3 = 3, v4 = 4;
    CHECK(host->send(a->member(), Channel::kReliable, kType, &v1, 4));
    CHECK(a->send(kHostMember, Channel::kReliable, kType, &v2, 4));
    CHECK(a->send(b->member(), Channel::kReliable, kType, &v3, 4));
    CHECK(b->send(kAllMembers, Channel::kUnreliable, kType + 1, &v4, 4));
    CHECK(!a->send(a->member(), Channel::kReliable, kType, &v1, 4));
    CHECK(!a->send(kHostMember, Channel::kReliable, 3, &v1, 4));  // (an engine type)
    w.step(10);
    auto value = [](const SessionEvent& e) {
        uint32_t v = 0;
        if (e.data.size() == 4) std::memcpy(&v, e.data.data(), 4);
        return v;
    };
    auto he = w.take(0), ae = w.take(1), be = w.take(2);
    CHECK(count(he, SessionEvent::Kind::kMessage) == 2);
    for (const auto& e : he)
        if (e.kind == SessionEvent::Kind::kMessage)
            CHECK((value(e) == 2 && e.member == a->member()) || (value(e) == 4 && e.member == b->member()));
    CHECK(count(ae, SessionEvent::Kind::kMessage) == 2);
    for (const auto& e : ae)
        if (e.kind == SessionEvent::Kind::kMessage)
            CHECK((value(e) == 1 && e.member == kHostMember) || (value(e) == 4 && e.member == b->member()));
    CHECK(count(be, SessionEvent::Kind::kMessage) == 1);
    for (const auto& e : be)
        if (e.kind == SessionEvent::Kind::kMessage) CHECK(value(e) == 3 && e.member == a->member() && e.type == kType);

    // b leaves: the host sees it go, a's table loses b's player
    const uint8_t bm = b->member();
    b->leave(w.now);
    w.all[2] = nullptr;
    w.step(10);
    he = w.take(0);
    bool left = false;
    for (const auto& e : he) left = left || (e.kind == SessionEvent::Kind::kMemberLeft && e.member == bm);
    CHECK(left);
    CHECK(host->roster().players.size() == 3 && a->roster().players.size() == 3);
    CHECK(same_roster(host->roster(), a->roster()));

    // the host goes: a's session ends
    host->leave(w.now);
    w.all[0] = nullptr;
    w.step(10);
    CHECK(a->ended());
}

void test_big_table() {
    // a table larger than one message (64 players with long names and 512 bytes of settings) travels as a block
    World w;
    auto host = Session::host(w.net.create(), config({"H"}, 1, 64));
    host->set_settings(std::vector<uint8_t>(512, 7));
    const Address at = host->endpoint().transport().local_address();
    w.add(host.get());
    std::vector<std::unique_ptr<Session>> guests;
    for (int i = 0; i < 9; ++i) {
        std::vector<std::string> names;
        for (int k = 0; k < 7; ++k) names.push_back(std::string(32, static_cast<char>('a' + k)));
        guests.push_back(Session::join(w.net.create(), config(names, 10 + i, 64), at, w.now));
        w.add(guests.back().get());
    }
    w.step(60);
    CHECK(host->roster().players.size() == 64);
    for (auto& g : guests) CHECK(same_roster(host->roster(), g->roster()));
    size_t joined = 0;
    for (auto& g : guests) joined += g->member() != kNoMember;
    CHECK(joined == 9);
    size_t ended = 0;
    for (auto& g : guests) ended += g->ended();
    CHECK(ended == 0);  // (9 guests of 7 players each and the host: 64, the maximum)
}

}  // namespace

void test_blocks() {
    // a game's large message (a state transfer) both ways between the host and a guest; a guest's to another guest through
    // the host (engine.session 3); not to all
    World w;
    auto host = Session::host(w.net.create(), config({"H"}, 1));
    const Address at = host->endpoint().transport().local_address();
    auto a = Session::join(w.net.create(), config({"A"}, 2), at, w.now);
    auto b = Session::join(w.net.create(), config({"B"}, 3), at, w.now);
    w.add(host.get());
    w.add(a.get());
    w.add(b.get());
    w.step(30);
    std::vector<uint8_t> big(300'000), back(70'000);
    for (size_t i = 0; i < big.size(); ++i) big[i] = static_cast<uint8_t>(i * 7 + (i >> 9));
    for (size_t i = 0; i < back.size(); ++i) back[i] = static_cast<uint8_t>(i * 13);
    CHECK(host->send_block(a->member(), kType + 1, big.data(), big.size()));
    CHECK(a->send_block(kHostMember, kType + 2, back.data(), back.size()));
    CHECK(a->can_relay_block());
    CHECK(a->send_block(b->member(), kType + 3, back.data(), back.size()));
    CHECK(!a->send_block(kAllMembers, kType + 3, back.data(), back.size()));
    CHECK(!host->send_block(kAllMembers, kType + 1, big.data(), big.size()));
    CHECK(!host->send_block(a->member(), 20, big.data(), big.size()));  // (a service's type: not a game's)
    w.take(0);
    w.take(1);
    w.take(2);
    w.step(240);
    bool got_big = false, got_back = false, got_relayed = false;
    for (const auto& e : w.take(2))
        if (e.kind == SessionEvent::Kind::kMessage && e.type == kType + 3) got_relayed = e.data == back && e.member == a->member();
    CHECK(got_relayed);
    for (const auto& e : w.take(1))
        if (e.kind == SessionEvent::Kind::kMessage && e.type == kType + 1) got_big = e.data == big && e.member == kHostMember;
    for (const auto& e : w.take(0))
        if (e.kind == SessionEvent::Kind::kMessage && e.type == kType + 2) got_back = e.data == back && e.member == a->member();
    CHECK(got_big && got_back);
}

void test_relay_block_old_host() {
    // a host of engine.session 2 does not pass blocks on: the guest knows it (can_relay_block) and its send is refused
    World w;
    SessionConfig hc = config({"H"}, 1);
    hc.endpoint.hello.capabilities.push_back({kCapabilitySession, 2, true});
    auto host = Session::host(w.net.create(), hc);
    const Address at = host->endpoint().transport().local_address();
    auto a = Session::join(w.net.create(), config({"A"}, 2), at, w.now);
    auto b = Session::join(w.net.create(), config({"B"}, 3), at, w.now);
    w.add(host.get());
    w.add(a.get());
    w.add(b.get());
    w.step(30);
    std::vector<uint8_t> x(5000, 7);
    CHECK(a->member() != kNoMember);
    CHECK(!a->can_relay_block());
    CHECK(!a->send_block(b->member(), kType + 3, x.data(), x.size()));
}

// the players' looks: they come with the JOIN, reach every guest with the table, and change later (a running game too)
// without touching anyone's readiness; a host before engine.session 4 refuses the change
void test_looks() {
    World w;
    SessionConfig hc = config({"H"}, 1);
    hc.local_looks = {"red"};
    SessionConfig ac = config({"A", "A2"}, 2);
    ac.local_looks = {"blue"};  // (A2: not said)
    auto host = Session::host(w.net.create(), hc);
    const Address at = host->endpoint().transport().local_address();
    auto a = Session::join(w.net.create(), ac, at, w.now);
    auto b = Session::join(w.net.create(), config({"B"}, 3), at, w.now);
    w.add(host.get());
    w.add(a.get());
    w.add(b.get());
    w.step(30);
    auto look = [&](const Session& s, const std::string& name) {
        for (const SessionPlayer& p : s.roster().players)
            if (p.name == name) return p.look;
        return std::string("(no such player)");
    };
    for (const Session* s : {host.get(), a.get(), b.get()})
        CHECK(look(*s, "H") == "red" && look(*s, "A") == "blue" && look(*s, "A2").empty() && look(*s, "B").empty());
    for (Session* s : {host.get(), a.get(), b.get()}) s->set_ready(true);
    w.step(30);
    CHECK(b->set_local_looks({std::string(200, 'x')}));
    w.step(30);
    CHECK(look(*a, "B") == std::string(kMaxLookSize, 'x') && look(*b, "B") == look(*a, "B"));
    CHECK(host->start(5));
    w.step(30);
    CHECK(a->seed() == 5 && b->seed() == 5 && host->seed() == 5);
    CHECK(a->set_local_looks({"green", "gold"}) && host->set_local_looks({}));
    w.step(30);
    for (const Session* s : {host.get(), a.get(), b.get()})
        CHECK(look(*s, "H").empty() && look(*s, "A") == "green" && look(*s, "A2") == "gold");
    CHECK(same_roster(host->roster(), a->roster()) && same_roster(host->roster(), b->roster()));

    World o;
    SessionConfig old = config({"H"}, 1);
    old.endpoint.hello.capabilities.push_back({kCapabilitySession, 3, true});
    auto oh = Session::host(o.net.create(), old);
    auto og = Session::join(o.net.create(), config({"A"}, 2), oh->endpoint().transport().local_address(), o.now);
    o.add(oh.get());
    o.add(og.get());
    o.step(30);
    CHECK(og->member() != kNoMember && !og->set_local_looks({"blue"}));
}

// a peer that connects and never joins gives its place back; the players who joined stay
void test_never_joins() {
    World w;
    auto host = Session::host(w.net.create(), config({"Ratchet"}, 1));
    const Address at = host->endpoint().transport().local_address();
    auto a = Session::join(w.net.create(), config({"Clank"}, 2), at, w.now);
    w.add(host.get());
    w.add(a.get());
    EndpointConfig c = config({}, 5).endpoint;
    c.hello.capabilities = {{kCapabilitySession, 3, true}};
    Endpoint silent(w.net.create(), c);
    silent.connect(at, w.now);
    auto run = [&](int frames) {
        for (int i = 0; i < frames; ++i) {
            w.step();
            silent.update(w.now);
        }
    };
    run(300);
    CHECK(host->endpoint().peers().size() == 2);
    run(400);
    CHECK(host->endpoint().peers().size() == 1 && a->member() != kNoMember && !a->ended());
    CHECK(host->roster().players.size() == 2);
}

// a host that makes its table up: a slot or a member out of range, or one slot twice, is no table
void test_made_up_table() {
    struct Row {
        uint8_t slot, member;
    };
    auto takes = [](std::vector<Row> rows) {
        World w;
        EndpointConfig hc = config({}, 1).endpoint;
        hc.hello.capabilities = {{kCapabilitySession, 3, true}};
        hc.listen = true;
        Endpoint host(w.net.create(), hc);
        auto guest = Session::join(w.net.create(), config({"Clank"}, 2), host.transport().local_address(), w.now);
        w.add(guest.get());
        Event e;
        for (int i = 0; i < 60; ++i) {
            w.step();
            host.update(w.now);
            while (host.poll(e)) {
                if (e.kind != Event::Kind::kConnected) continue;
                const uint8_t member = 1;
                host.send(e.peer, Channel::kReliable, 3, &member, 1);  // the welcome
                std::vector<uint8_t> b;
                Writer t(b);
                t.u32(9);
                t.u8(1);
                t.u8(64);
                t.varint(0);
                t.varint(rows.size());
                for (const Row& r : rows) {
                    t.u8(r.slot);
                    t.u8(r.member);
                    t.u8(0);
                    t.u8(1);
                    t.str("x");
                }
                host.send_block(e.peer, 4, b.data(), b.size());  // the table
            }
        }
        return guest->roster().revision == 9;
    };
    CHECK(takes({{0, 0}, {63, 1}}));
    CHECK(!takes({{0, 0}, {64, 1}}));
    CHECK(!takes({{0, 0}, {200, 1}}));
    CHECK(!takes({{1, 0}, {1, 1}}));
    CHECK(!takes({{0, 0}, {1, kAllMembers}}));
    CHECK(!takes({{0, 0}, {1, kNoMember}}));
}

// a name is one clean line on every machine, and a long one is cut between two characters: its owner's, and one that an
// earlier version cut inside a character
void test_names() {
    World w;
    const std::string long_name = std::string(31, 'a') + "\xc3\xa8 di Veldin";
    auto host = Session::host(w.net.create(), config({long_name}, 1));
    auto guest = Session::join(w.net.create(), config({"Clank\nand\x1b co"}, 2), host->endpoint().transport().local_address(), w.now);
    EndpointConfig ec = config({}, 3).endpoint;
    ec.hello.capabilities = {{kCapabilitySession, 3, true}};
    Endpoint old(w.net.create(), ec);
    CHECK(old.connect(host->endpoint().transport().local_address(), w.now) != 0);
    w.add(host.get());
    w.add(guest.get());
    Event e;
    for (int i = 0; i < 120; ++i) {
        w.step();
        old.update(w.now);
        while (old.poll(e)) {
            if (e.kind != Event::Kind::kConnected) continue;
            std::vector<uint8_t> b;
            Writer j(b);
            j.u8(1);
            j.str(std::string(31, 'b') + "\xc3");
            old.send(e.peer, Channel::kReliable, 2, b.data(), b.size());  // the join
        }
    }
    for (const Session* s : {host.get(), guest.get()}) {
        CHECK(s->roster().players.size() == 3);
        for (const SessionPlayer& p : s->roster().players) {
            if (p.member == kHostMember) CHECK(p.name == std::string(31, 'a'));
            else CHECK(p.name == "Clank and co" || p.name == std::string(31, 'b'));
        }
    }
    CHECK(host->set_local_players({long_name, "\x01"}));
    CHECK(host->roster().players.size() == 4 && host->roster().of_member(kHostMember)[1]->name == "?");
}

namespace {

// a host's transport as it is on the internet: the simulated machines 2, 3, .. are at the addresses of `houses`
class Street final : public Transport {
public:
    Street(std::unique_ptr<Transport> t, const std::vector<int>& houses) : t_(std::move(t)), houses_(houses) {}
    bool send(const Address& to, const uint8_t* data, size_t size) override { return t_->send(Address::loopback(to.port), data, size); }
    int receive(Address& from, uint8_t* buf, size_t capacity) override {
        const int n = t_->receive(from, buf, capacity);
        uint32_t machine = 0;
        std::memcpy(&machine, from.bytes, 4);
        if (n >= 0) from = Address::ipv4(203, 0, 113, static_cast<uint8_t>(houses_.at(machine)), static_cast<uint16_t>(machine));
        return n;
    }
    Address local_address() const override { return t_->local_address(); }

private:
    std::unique_ptr<Transport> t_;
    const std::vector<int>& houses_;
};

struct Town : World {
    std::vector<int> houses{0, 0};  // by machine (1: the host)
    std::vector<std::unique_ptr<Session>> guests;
    std::unique_ptr<Session> host;
    Address at;
    explicit Town(uint8_t max_players = 4) {
        host = Session::host(std::make_unique<Street>(net.create(), houses), config({"Ratchet"}, 1, max_players));
        at = host->endpoint().transport().local_address();
        add(host.get());
    }
    std::unique_ptr<Transport> machine(int house) {
        houses.push_back(house);
        return net.create();
    }
    Session& join(int house, std::vector<std::string> names = {"Clank"}) {
        guests.push_back(Session::join(machine(house), config(std::move(names), 100 + guests.size()), at, now));
        add(guests.back().get());
        step(30);
        return *guests.back();
    }
    bool told(Reason r) { return ended_by(take(got.size() - 1), r); }  // the last guest
};

// connections that never join take no player's place, and one address with any number of them pushes out only its own
void test_silent_peers() {
    Town w;
    std::vector<std::unique_ptr<Endpoint>> silent;
    EndpointConfig c = config({}, 5).endpoint;
    c.hello.capabilities = {{kCapabilitySession, 3, true}};
    auto more = [&](int n, int house) {
        for (int i = 0; i < n; ++i) {
            c.seed = 1000 + silent.size();
            silent.push_back(std::make_unique<Endpoint>(w.machine(house), c));
            silent.back()->connect(w.at, w.now);
        }
    };
    more(1, 2);  // (a slow one of another house)
    auto run = [&](int frames) {
        for (int i = 0; i < frames; ++i) {
            w.step();
            for (auto& s : silent) s->update(w.now);
        }
    };
    run(10);
    more(60, 1);
    run(30);
    CHECK(w.host->endpoint().peers().size() == 16);
    CHECK(silent[0]->peers().size() == 1);
    CHECK(w.host->roster().players.size() == 1);
    for (int house : {3, 4, 5}) CHECK(w.join(house).member() != kNoMember);
    CHECK(w.host->roster().players.size() == 4);
    w.join(6);
    CHECK(w.told(Reason::kSessionFull));  // (and it is still a game of four)
}

// a player the host removed is told so at each try, from any machine at that address, for ten minutes; the others there who
// play go on, and one the game itself dropped comes back
void test_kept_out() {
    Town w(8);
    Session& a = w.join(1);
    Session& sibling = w.join(1);
    CHECK(a.member() != kNoMember && sibling.member() != kNoMember);
    CHECK(w.host->kick(a.member()));
    w.step(10);
    CHECK(a.ended());
    Session& again = w.join(1);
    CHECK(again.member() != kNoMember);
    CHECK(w.host->kick(again.member(), true));
    w.step(10);
    CHECK(w.told(Reason::kKicked));
    for (int i = 0; i < 3; ++i) {
        CHECK(w.join(1).member() == kNoMember);
        CHECK(w.told(Reason::kKicked));
    }
    CHECK(w.join(2).member() != kNoMember);
    CHECK(!sibling.ended() && w.host->roster().players.size() == 3);
    w.step(60 * 60 * 10);
    CHECK(w.join(1).member() != kNoMember);
}

// a game on the public list: a second machine from one address has a place, more than half of them it has not. A couch of
// three is one machine, and a game that is not listed has no such limit
void test_listed() {
    Town w;
    w.host->set_listed(true);
    CHECK(w.join(1).member() != kNoMember);
    CHECK(w.join(1).member() != kNoMember);
    CHECK(w.join(1).member() == kNoMember);
    CHECK(w.told(Reason::kSessionFull));
    CHECK(w.join(2).member() != kNoMember);
    Town couch;
    couch.host->set_listed(true);
    CHECK(couch.join(1, {"Clank", "Qwark", "Skidd"}).member() != kNoMember);
    Town friends;
    for (int i = 0; i < 3; ++i) CHECK(friends.join(1).member() != kNoMember);
}

}  // namespace

int main() {
    test_lobby();
    test_blocks();
    test_relay_block_old_host();
    test_big_table();
    test_looks();
    test_never_joins();
    test_made_up_table();
    test_names();
    test_silent_peers();
    test_kept_out();
    test_listed();
    return finish("net_session");
}
