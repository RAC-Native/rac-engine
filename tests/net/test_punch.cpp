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
    std::function<std::unique_ptr<Transport>(std::unique_ptr<Transport>)> guest_wrap;
    explicit Pair(uint64_t seed) : net(seed) {}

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
        auto ht = RelayTransport::host(make(net, hk), at, 1);
        host_t = ht.get();
        host = Session::host(std::move(ht), config("Ratchet", 1));
        frames(40);  // (a lost request is sent again after 250 ms)
        if (!host_t->ready()) return false;
        auto gs = make(net, gk);
        if (guest_wrap) gs = guest_wrap(std::move(gs));
        auto gt = RelayTransport::join(std::move(gs), at, host_t->code(), 2);
        guest_t = gt.get();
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
    test_fallback();
    test_forgotten();
    test_kept_out();
    test_stolen_path(false);
    test_stolen_path(true);
    return finish("net_punch");
}
