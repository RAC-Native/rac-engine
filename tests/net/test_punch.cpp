// Hole punching over the relay (relay.h, online.md 9.15) on the simulated network's NAT models: a host and a guest, each
// behind no NAT or one of four kinds, meet through a relay; where the two NATs allow it their datagrams go direct (the
// relay forwards nothing more), elsewhere they stay relayed; either way the session works. A direct path that breaks falls
// back to the relay without the session noticing, and is found again later.
#include <rac/net/relay.h>
#include <rac/net/session.h>

#include <cstdio>
#include <cstring>
#include <functional>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;
constexpr uint32_t kType = kFirstGameMessageType;
using Nat = LoopbackNetwork::Nat;
enum Kind { kOpen, kFull, kRestricted, kPortRestricted, kSymmetric };
const char* kNames[] = {"open", "full cone", "restricted", "port-restricted", "symmetric"};

std::unique_ptr<Transport> make(LoopbackNetwork& net, Kind k) {
    switch (k) {
        case kOpen: return net.create();
        case kFull: return net.create_behind_nat(Nat::kFullCone);
        case kRestricted: return net.create_behind_nat(Nat::kRestricted);
        case kPortRestricted: return net.create_behind_nat(Nat::kPortRestricted);
        case kSymmetric: return net.create_behind_nat(Nat::kSymmetric);
    }
    return nullptr;
}

// the textbook table: a symmetric NAT meets only a side that lets any port of its host in
bool punchable(Kind a, Kind b) {
    if (a > b) std::swap(a, b);
    if (b != kSymmetric) return true;
    return a != kPortRestricted && a != kSymmetric;
}

SessionConfig config(std::string name, uint64_t seed) {
    SessionConfig c;
    c.endpoint.hello.game_id = 4;
    c.endpoint.hello.build = "punch-test";
    c.endpoint.seed = seed;
    c.local_names = {std::move(name)};
    return c;
}

struct Pair {
    LoopbackNetwork net;
    uint64_t now = 1'000'000;
    std::unique_ptr<RelayServer> relay;
    RelayTransport *host_t = nullptr, *guest_t = nullptr;
    std::unique_ptr<Session> host, guest;
    uint32_t got = 0;  // messages the guest received
    std::function<std::unique_ptr<Transport>(std::unique_ptr<Transport>)> guest_wrap, host_wrap;
    bool host_opens = false, guest_opens = false;  // whose router opens a port when asked
    int asked = 0;
    std::vector<RelayTransport::PathReport> said_host, said_guest;
    explicit Pair(uint64_t seed) : net(seed) {}

    // a router that takes half a second to answer
    struct Mapper final : PortMapper {
        Pair& pair;
        Address inside;
        bool opens;
        uint64_t at;
        Mapper(Pair& p, Address i, bool o) : pair(p), inside(i), opens(o), at(p.now + 500'000) {}
        PortMapResult result() const override {
            PortMapResult r;
            if (pair.now < at) return r;
            r.external = opens ? pair.net.open_port(inside) : Address{};
            r.state = r.external.valid() ? PortMapResult::State::kOpen : PortMapResult::State::kNone;
            r.detail = r.external.valid() ? "test" : "no router answered";
            return r;
        }
    };
    void maps(RelayTransport& t, const Address& inside, bool opens) {
        if (host_opens || guest_opens)
            t.set_port_mapping([this, inside, opens] {
                ++asked;
                return std::make_unique<Mapper>(*this, inside, opens);
            });
    }

    void frame() {
        now += kStep;
        net.set_time(now);
        relay->update(now);
        if (host) {
            host->update(now);
            SessionEvent e;
            while (host->poll(e)) {}
        }
        if (guest) {
            guest->update(now);
            SessionEvent e;
            while (guest->poll(e)) got += e.kind == SessionEvent::Kind::kMessage;
        } else if (guest_t) {
            guest_t->poll(now);
        }
    }
    void frames(int n) {
        for (int i = 0; i < n; ++i) frame();
    }
    bool setup(Kind hk, Kind gk) {
        RelayConfig rc;
        rc.seed = 3;
        relay = std::make_unique<RelayServer>(net.create(), rc);
        const Address at = relay->transport().local_address();
        auto hs = make(net, hk);
        const Address host_inside = hs->local_address();
        if (host_wrap) hs = host_wrap(std::move(hs));
        auto ht = RelayTransport::host(std::move(hs), at, 1);
        host_t = ht.get();
        maps(*host_t, host_inside, host_opens);
        host = Session::host(std::move(ht), config("Ratchet", 1));
        frames(40);  // (a lost request is sent again after 250 ms)
        if (!host_t->ready()) return false;
        auto gs = make(net, gk);
        const Address guest_inside = gs->local_address();
        if (guest_wrap) gs = guest_wrap(std::move(gs));
        auto gt = RelayTransport::join(std::move(gs), at, host_t->code(), 2);
        guest_t = gt.get();
        maps(*guest_t, guest_inside, guest_opens);
        auto keep = std::move(gt);
        frames(40);
        if (!guest_t->ready()) return false;
        guest = Session::join(std::move(keep), config("Clank", 2), guest_t->host_address(), now);
        for (int i = 0; i < 120 && guest->member() == kNoMember; ++i) frame();
        return guest->member() != kNoMember;
    }
    // ten messages, host to guest; true when all arrive
    bool talk() {
        const uint32_t before = got;
        for (uint32_t i = 0; i < 10; ++i) host->send(guest->member(), Channel::kReliable, kType, &i, 4);
        frames(30);
        return got == before + 10;
    }
};

// a guest's socket with an onlooker who sees everything it sends
class Watched final : public Transport {
public:
    Watched(std::unique_ptr<Transport> t, std::function<void(const uint8_t*, size_t)> see) : t_(std::move(t)), see_(std::move(see)) {}
    bool send(const Address& to, const uint8_t* data, size_t size) override {
        see_(data, size);
        return t_->send(to, data, size);
    }
    int receive(Address& from, uint8_t* buf, size_t capacity) override { return t_->receive(from, buf, capacity); }
    Address local_address() const override { return t_->local_address(); }

private:
    std::unique_ptr<Transport> t_;
    std::function<void(const uint8_t*, size_t)> see_;
};

void test_matrix() {
    int direct = 0, relayed = 0;
    for (int hk = kOpen; hk <= kSymmetric; ++hk)
        for (int gk = kOpen; gk <= kSymmetric; ++gk) {
            Pair p(100 + hk * 5 + gk);
            p.net.set_conditions({15'000, 5'000, 0.02, 0.0});
            const bool up = p.setup(Kind(hk), Kind(gk));
            CHECK(up);
            if (!up) {
                std::fprintf(stderr, "host %s, guest %s: no session (host %d, guest %d, member %d)\n", kNames[hk], kNames[gk],
                             p.host_t && p.host_t->ready(), p.guest_t && p.guest_t->ready(), p.guest ? p.guest->member() : -1);
                continue;
            }
            p.frames(180);  // (3 s: the probing window and then some)
            const bool want = punchable(Kind(hk), Kind(gk));
            const Address g = p.guest_t->local_address(), h = p.host_t->local_address();
            const bool is = p.host_t->direct(g) && p.guest_t->direct(h);
            if (is != want)
                std::fprintf(stderr, "host %s, guest %s: %s, expected %s\n", kNames[hk], kNames[gk],
                             is ? "direct" : "relayed", want ? "direct" : "relayed");
            CHECK(is == want);
            const uint64_t fwd = p.relay->forwarded();
            CHECK(p.talk());
            if (want) CHECK(p.relay->forwarded() == fwd);  // (nothing through the relay any more)
            else CHECK(p.relay->forwarded() > fwd);
            (want ? direct : relayed) += 1;
        }
    std::printf("NAT pairs: %d direct, %d relayed\n", direct, relayed);
    CHECK(direct == 22 && relayed == 3);  // (relayed: symmetric with port-restricted, either way, and with symmetric)
}

// a port open on either router: every pair goes direct, the three above too
void test_open_port(bool host_opens, bool guest_opens) {
    int direct = 0;
    for (int hk = kFull; hk <= kSymmetric; ++hk)
        for (int gk = kFull; gk <= kSymmetric; ++gk) {
            Pair p(200 + hk * 5 + gk);
            p.net.set_conditions({15'000, 5'000, 0.02, 0.0});
            p.host_opens = host_opens;
            p.guest_opens = guest_opens;
            CHECK(p.setup(Kind(hk), Kind(gk)));
            p.frames(60 * 6);
            const Address g = p.guest_t->local_address(), h = p.host_t->local_address();
            const bool is = p.host_t->direct(g) && p.guest_t->direct(h);
            if (!is) std::fprintf(stderr, "port open (host %d, guest %d), host %s, guest %s: relayed\n", host_opens, guest_opens, kNames[hk], kNames[gk]);
            CHECK(is);
            direct += is;
            const uint64_t fwd = p.relay->forwarded();
            CHECK(p.talk());
            CHECK(p.relay->forwarded() == fwd);
            // (the guest's router is asked only when punching alone found nothing in its first window)
            CHECK(p.asked >= 1 && p.asked <= (punchable(Kind(hk), Kind(gk)) || host_opens ? 1 : 2));
            p.frames(60 * 40);  // (and it stays so)
            CHECK(p.host_t->direct(g) && p.guest_t->direct(h) && p.host_t->fallbacks() == 0 && p.guest_t->fallbacks() == 0);
        }
    CHECK(direct == 16);
}

// the open port and the internet: someone with no code asks what is there and tries to join by address. With the port open by the
// setting nobody answers him, whatever he sends
void test_stranger() {
    Pair p(304);
    p.net.set_conditions({15'000, 0, 0.0, 0.0});
    p.host_opens = true;
    Transport* socket = nullptr;
    p.host_wrap = [&](std::unique_ptr<Transport> t) {
        socket = t.get();
        return t;
    };
    CHECK(p.setup(kSymmetric, kSymmetric));
    p.frames(120);
    const Address open = p.net.open_port(socket->local_address());
    CHECK(open.valid());
    auto watch = p.net.create();
    auto outside = p.net.create();
    auto stranger = Session::join(std::move(outside), config("Stranger", 9), open, p.now);
    const uint8_t magics[2][4] = {{'R', 'A', 'C', 'N'}, {'R', 'A', 'C', 'R'}};
    uint32_t r = 7;
    size_t answers = 0;
    for (int i = 0; i < 60 * 12; ++i) {
        for (int k = 0; k < 4; ++k) {  // (rubbish that looks like each wire, every kind)
            uint8_t d[300];
            for (uint8_t& b : d) b = static_cast<uint8_t>((r = r * 1664525u + 1013904223u) >> 16);
            std::memcpy(d, magics[k & 1], 4);
            d[4] = static_cast<uint8_t>(i % 16);
            watch->send(open, d, 5 + r % 290);
        }
        stranger->update(p.now);
        p.frame();
        Address from;
        uint8_t buf[1500];
        while (watch->receive(from, buf, sizeof buf) >= 0) ++answers;
    }
    CHECK(answers == 0);
    CHECK(stranger->member() == kNoMember);
    CHECK(p.host->roster().players.size() == 2 && !p.host->ended() && !p.guest->ended() && p.talk());
    // the host lets anyone join by address: the same player gets in
    p.host_t->set_strangers(true);
    stranger = Session::join(p.net.create(), config("Stranger", 10), open, p.now);
    for (int i = 0; i < 120; ++i) {
        stranger->update(p.now);
        p.frame();
    }
    CHECK(stranger->member() != kNoMember && p.host->roster().players.size() == 3);
}

// what the log is told: direct and by which way; relayed and why, once
void test_reports() {
    const auto last = [](RelayTransport& t, int& n) {
        RelayTransport::PathReport r, x;
        while (t.poll_path(x)) r = x, ++n;
        return r;
    };
    {
        Pair p(301);
        p.net.set_conditions({15'000, 0, 0.0, 0.0});
        p.host_opens = true;
        CHECK(p.setup(kPortRestricted, kSymmetric));
        p.frames(60 * 6);
        int n = 0;
        RelayTransport::PathReport r = last(*p.guest_t, n);
        CHECK(n == 1 && r.direct && r.peer == p.host_t->local_address() && r.why.find("open on the other player's router") != std::string::npos);
        n = 0;
        r = last(*p.host_t, n);
        CHECK(n == 1 && r.direct && r.why.find("this router: port open (test)") != std::string::npos);
    }
    Pair p(302);
    p.net.set_conditions({15'000, 0, 0.0, 0.0});
    CHECK(p.setup(kSymmetric, kSymmetric));
    p.frames(60 * 70);
    int n = 0;
    const RelayTransport::PathReport r = last(*p.host_t, n);
    CHECK(n == 1 && !r.direct && r.why.find("no direct way") != std::string::npos);
}

// a peer that sends rubbish as its candidates, or private addresses, or a new list all the time
void test_hostile_candidates() {
    Pair p(303);
    p.net.set_conditions({15'000, 0, 0.0, 0.0});
    // (someone behind a router that lets anyone in: its public address has a port)
    auto victim = p.net.create_behind_nat(Nat::kFullCone), other = p.net.create();
    const uint8_t hello = 1;
    victim->send(other->local_address(), &hello, 1);
    p.net.set_time(p.now += 100'000);
    Address target;
    uint8_t got[8];
    CHECK(other->receive(target, got, sizeof got) == 1 && target.port != 0);
    int probes = 0;  // the host's, to anyone
    p.host_wrap = [&](std::unique_ptr<Transport> t) {
        return std::make_unique<Watched>(std::move(t), [&](const uint8_t* d, size_t size) { probes += size == 21 && d[4] == 10; });
    };
    std::vector<uint8_t> token;
    Transport* guest_socket = nullptr;
    p.guest_wrap = [&](std::unique_ptr<Transport> t) {
        guest_socket = t.get();
        return std::make_unique<Watched>(std::move(t), [&](const uint8_t* d, size_t size) {
            if (size == 21 && d[4] == 10) token.assign(d + 13, d + 21);
        });
    };
    CHECK(p.setup(kSymmetric, kSymmetric));
    p.frames(60);
    CHECK(token.size() == 8);
    const Address host = p.host_t->local_address(), relay = p.relay->transport().local_address();
    const auto send = [&](const std::vector<uint8_t>& rest, bool good_token) {
        std::vector<uint8_t> d = {'R', 'A', 'C', 'R', 6, host.bytes[0], host.bytes[1], host.bytes[2], host.bytes[3], 'R', 'A', 'C', 'R', 14};
        for (uint8_t b : token) d.push_back(good_token ? b : static_cast<uint8_t>(~b));
        d.insert(d.end(), rest.begin(), rest.end());
        guest_socket->send(relay, d.data(), d.size());
    };
    const auto address = [](const Address& a, uint16_t port) {
        std::vector<uint8_t> d = {static_cast<uint8_t>(a.family)};
        d.insert(d.end(), a.bytes, a.bytes + 16);
        d.push_back(static_cast<uint8_t>(port));
        d.push_back(static_cast<uint8_t>(port >> 8));
        return d;
    };
    size_t reached = 0;
    const auto drain = [&] {
        Address from;
        uint8_t buf[1500];
        while (victim->receive(from, buf, sizeof buf) >= 0) ++reached;
    };
    std::vector<uint8_t> one = address(target, target.port);
    one.insert(one.begin(), 1);
    send(one, false);  // (not the token the relay gave the pair)
    send({}, true);
    send({200}, true);
    send({4, 1, 2, 3}, true);
    std::vector<uint8_t> home = address(Address::ipv4(192, 168, 1, 1, 0), 80);
    home.insert(home.begin(), 1);
    send(home, true);
    p.frames(120);
    drain();
    CHECK(reached == 0);
    CHECK(probes > 0);
    probes = 0;
    for (int i = 0; i < 60 * 60; ++i) {
        std::vector<uint8_t> d = address(target, static_cast<uint16_t>(target.port + i % 200));
        d.insert(d.begin(), 1);
        if (i % 4 == 0) send(d, true);
        p.frame();
    }
    drain();
    CHECK(reached == 0);  // (someone else's address, with the right token too: only the peer's own is tried)
    CHECK(probes < 200);
    probes = 0;
    const Address own = p.host_t->peer_public_address(p.guest_t->local_address());
    for (int i = 0; i < 60 * 60; ++i) {
        std::vector<uint8_t> d = address(own, static_cast<uint16_t>(own.port + 1 + i % 200));
        d.insert(d.begin(), 1);
        if (i % 4 == 0) send(d, true);
        p.frame();
    }
    CHECK(probes > 60);  // (some 40 without them)
    CHECK(probes < 1'000);                // (a minute of new lists: eight windows more at most, not 200 probes a second)
    CHECK(!p.host->ended() && !p.guest->ended() && p.talk());
    CHECK(!p.host_t->direct(p.guest_t->local_address()));
}

void test_fallback() {
    Pair p(7);
    p.net.set_conditions({15'000, 5'000, 0.0, 0.0});
    CHECK(p.setup(kRestricted, kPortRestricted));
    p.frames(180);
    const Address g = p.guest_t->local_address(), h = p.host_t->local_address();
    CHECK(p.host_t->direct(g) && p.guest_t->direct(h));
    // the direct path breaks (a router reboots, a firewall changes): both fall back to the relay within ~3 s
    const Address hp = p.guest_t->peer_public_address(h), gp = p.host_t->peer_public_address(g);
    p.net.cut(hp, gp, true);
    p.frames(240);
    CHECK(!p.host_t->direct(g) && !p.guest_t->direct(h));
    CHECK(p.host_t->fallbacks() == 1 && p.guest_t->fallbacks() == 1);
    CHECK(!p.host->ended() && !p.guest->ended());
    const uint64_t fwd = p.relay->forwarded();
    CHECK(p.talk());
    CHECK(p.relay->forwarded() > fwd);
    // the path comes back: found again at the next try (30 s)
    p.net.cut(hp, gp, false);
    p.frames(60 * 32);
    CHECK(p.host_t->direct(g) && p.guest_t->direct(h));
    CHECK(p.talk());
}

void test_stolen_path(bool data_too) {
    // the onlooker sends the guest's probes on as its own, before the guest's arrive, and goes on for as long as the game; with
    // data_too, everything the guest sends, so that what the host hears from it is authentic: the host must not send the guest's
    // datagrams to it
    Pair p(41);
    p.net.set_conditions({15'000, 0, 0.0, 0.0});
    auto onlooker = p.net.create();
    std::vector<uint8_t> probe, direct;
    auto forge = [&] {
        const Address host_at = p.guest_t->peer_public_address(p.host_t->local_address());
        for (uint8_t kind : {10, 11}) {
            probe[4] = kind;
            onlooker->send(host_at, probe.data(), probe.size());
        }
    };
    p.guest_wrap = [&](std::unique_ptr<Transport> t) {
        return std::make_unique<Watched>(std::move(t), [&](const uint8_t* d, size_t size) {
            if (data_too && size > 9 && (d[4] == 6 || d[4] == 12)) {  // (FORWARD u32 to, DIRECT u32 from: the same then)
                direct.assign(d, d + size);
                direct[4] = 12;
                const Address me = p.guest_t->local_address();
                std::memcpy(direct.data() + 5, me.bytes, 4);
                onlooker->send(p.guest_t->peer_public_address(p.host_t->local_address()), direct.data(), direct.size());
            }
            if (size != 21 || (d[4] != 10 && d[4] != 11)) return;
            probe.assign(d, d + size);
            forge();
        });
    };
    CHECK(p.setup(kOpen, kOpen));
    size_t thrown = 0;
    for (int i = 0; i < 60 * 70; ++i) {
        if (!probe.empty()) forge();
        p.frame();
        Address from;
        uint8_t buf[1500];
        int n;
        while ((n = onlooker->receive(from, buf, sizeof buf)) >= 0) thrown += n > 5 && buf[4] == 12;
        if (i % 300 == 0) CHECK(p.talk());
    }
    CHECK(thrown > 0 && thrown < 300);  // (it did fool the host into trying, and not for long)
    CHECK(!p.host_t->direct(p.guest_t->local_address()));
    CHECK(!p.host->ended() && !p.guest->ended() && p.talk());
}

}  // namespace

// a peer in the game stays known, by either path; one that left is forgotten, and no longer probed
void test_forgotten() {
    for (const Kind k : {kRestricted, kSymmetric}) {
        Pair p(70 + k);
        CHECK(p.setup(k, k));
        p.frames(90 * 60);
        CHECK(p.talk() && p.host_t->known_peers() == 1);
        CHECK(p.host_t->direct(p.guest_t->local_address()) == (k == kRestricted));
        p.guest.reset();
        p.guest_t = nullptr;
        p.frames(80 * 60);
        CHECK(p.host_t->known_peers() == 0);
    }
}

// a removed player who joins again by the code has a new number at the relay, and the same address
void test_kept_out() {
    for (const bool other_house : {false, true}) {
        Pair p(80);
        std::shared_ptr<Transport> socket;
        class Shared final : public Transport {
        public:
            explicit Shared(std::shared_ptr<Transport> t) : t_(std::move(t)) {}
            bool send(const Address& to, const uint8_t* data, size_t size) override { return t_->send(to, data, size); }
            int receive(Address& from, uint8_t* buf, size_t capacity) override { return t_->receive(from, buf, capacity); }
            Address local_address() const override { return t_->local_address(); }

        private:
            std::shared_ptr<Transport> t_;
        };
        p.guest_wrap = [&](std::unique_ptr<Transport> t) {
            socket = std::move(t);
            return std::make_unique<Shared>(socket);
        };
        CHECK(p.setup(kRestricted, kSymmetric));
        const Address before = p.guest_t->local_address();
        CHECK(p.host->kick(p.guest->member(), true));
        p.frames(120);  // (the relay gives the address to a new client after a second)
        CHECK(p.guest->ended());
        p.guest.reset();
        if (other_house) socket = p.net.create();
        auto t = RelayTransport::join(std::make_unique<Shared>(socket), p.relay->transport().local_address(), p.host_t->code(), 9);
        p.guest_t = t.get();
        p.frames(40);
        CHECK(p.guest_t->ready() && p.guest_t->local_address() != before);
        const Address host_at = p.guest_t->host_address();
        p.guest = Session::join(std::move(t), config("Clank", 9), host_at, p.now);
        p.frames(120);
        CHECK(p.guest->ended() == !other_house);
        CHECK(p.host->roster().players.size() == (other_house ? 2u : 1u));
    }
}

int main() {
    test_matrix();
    test_open_port(true, false);
    test_open_port(false, true);
    test_open_port(true, true);
    test_stranger();
    test_reports();
    test_hostile_candidates();
    test_fallback();
    test_forgotten();
    test_kept_out();
    test_stolen_path(false);
    test_stolen_path(true);
    return finish("net_punch");
}
