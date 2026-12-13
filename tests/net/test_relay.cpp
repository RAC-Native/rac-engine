// rac/net/relay.h on the simulated network: a host registers and gets a code, guests join with it, a whole Session (lobby,
// start, messages) runs through the relay with its end-to-end encryption, the relay never sees a plaintext, a wrong code is
// refused, unpadded requests get no answer, forwards across sessions are dropped, the silent expire, keepalives keep the
// living, a relay lost leaves its clients failed, and a datagram not of the relay's wire passes through both ways.
#include <rac/net/relay.h>
#include <rac/net/session.h>
#include <rac/net/wire.h>

#include <algorithm>
#include <cstring>
#include <deque>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;
constexpr uint32_t kType = kFirstGameMessageType;

// every datagram the relay server receives, kept to look for plaintext in
class Spy final : public Transport {
public:
    Spy(std::unique_ptr<Transport> inner, std::vector<std::vector<uint8_t>>* seen) : inner_(std::move(inner)), seen_(seen) {}
    bool send(const Address& to, const uint8_t* data, size_t size) override { return inner_->send(to, data, size); }
    int receive(Address& from, uint8_t* buf, size_t capacity) override {
        const int n = inner_->receive(from, buf, capacity);
        if (n > 0) seen_->emplace_back(buf, buf + n);
        return n;
    }
    Address local_address() const override { return inner_->local_address(); }

private:
    std::unique_ptr<Transport> inner_;
    std::vector<std::vector<uint8_t>>* seen_;
};

SessionConfig config(std::vector<std::string> names, uint64_t seed) {
    SessionConfig c;
    c.endpoint.hello.game_id = 4;
    c.endpoint.hello.build = "relay-test";
    c.endpoint.seed = seed;
    c.local_names = std::move(names);
    return c;
}

bool contains(const std::vector<uint8_t>& hay, const uint8_t* needle, size_t n) {
    return std::search(hay.begin(), hay.end(), needle, needle + n) != hay.end();
}

void test_session_through_relay() {
    LoopbackNetwork net(11);
    uint64_t now = 1'000'000;
    std::vector<std::vector<uint8_t>> seen;
    RelayConfig rc;
    rc.seed = 5;
    RelayServer relay(std::make_unique<Spy>(net.create(), &seen), rc);
    const Address relay_at = relay.transport().local_address();

    auto ht = RelayTransport::host(net.create(), relay_at, 1);
    RelayTransport* host_t = ht.get();
    host_t->set_punching(false);  // (this test is the relayed path: punching is test_punch's)
    auto host = Session::host(std::move(ht), config({"Ratchet"}, 1));
    CHECK(host->valid());
    auto step = [&](int n, std::vector<Session*> sessions, std::vector<RelayTransport*> waiting = {}) {
        for (int i = 0; i < n; ++i) {
            now += kStep;
            net.set_time(now);
            relay.update(now);
            for (RelayTransport* t : waiting) t->poll(now);
            for (Session* s : sessions) {
                s->update(now);
                SessionEvent e;
                while (s->poll(e)) {}
            }
        }
    };
    step(5, {host.get()});
    CHECK(host_t->ready() && host_t->code() != 0);
    CHECK(relay.sessions() == 1 && relay.clients() == 1);
    CHECK(host_t->local_address().family == Address::Family::kRelay);

    // two guests join with the code: their transports become ready, then their Sessions join the host's relay address
    auto at = RelayTransport::join(net.create(), relay_at, host_t->code(), 2);
    auto bt = RelayTransport::join(net.create(), relay_at, host_t->code(), 3);
    RelayTransport *a_t = at.get(), *b_t = bt.get();
    a_t->set_punching(false);
    b_t->set_punching(false);
    step(5, {host.get()}, {a_t, b_t});
    CHECK(a_t->ready() && b_t->ready());
    CHECK(a_t->host_address() == host_t->local_address() && b_t->host_address() == host_t->local_address());
    CHECK(relay.clients() == 3);
    auto a = Session::join(std::move(at), config({"Clank"}, 2), a_t->host_address(), now);
    auto b = Session::join(std::move(bt), config({"Qwark"}, 3), b_t->host_address(), now);
    step(30, {host.get(), a.get(), b.get()});
    CHECK(a->member() != kNoMember && b->member() != kNoMember);
    CHECK(host->roster().players.size() == 3);

    host->set_ready(true);
    a->set_ready(true);
    b->set_ready(true);
    step(10, {host.get(), a.get(), b.get()});
    CHECK(host->start(0xabcd));
    step(10, {host.get(), a.get(), b.get()});
    CHECK(a->roster().phase == Roster::Phase::kRunning && b->roster().phase == Roster::Phase::kRunning);

    // a recognisable message, guest to guest (through the host, through the relay); it must arrive and never be seen
    const uint8_t secret[16] = {'R', 'A', 'C', '-', 'P', 'L', 'A', 'I', 'N', 'T', 'E', 'X', 'T', '!', 0x5a, 0xa5};
    CHECK(a->send(b->member(), Channel::kReliable, kType, secret, sizeof secret));
    bool got = false;
    for (int i = 0; i < 20 && !got; ++i) {
        now += kStep;
        net.set_time(now);
        relay.update(now);
        for (Session* s : {host.get(), a.get()}) {
            s->update(now);
            SessionEvent e;
            while (s->poll(e)) {}
        }
        b->update(now);
        SessionEvent e;
        while (b->poll(e))
            if (e.kind == SessionEvent::Kind::kMessage && e.data.size() == sizeof secret &&
                std::memcmp(e.data.data(), secret, sizeof secret) == 0)
                got = true;
    }
    CHECK(got);
    CHECK(relay.forwarded() > 0);
    bool leaked = false;
    for (const auto& d : seen) leaked = leaked || contains(d, secret, sizeof secret) || contains(d, (const uint8_t*)"Clank", 5);
    CHECK(!leaked);

    // keepalives: 40 s of play and nobody expires
    for (int i = 0; i < 2400; ++i) {
        now += kStep;
        net.set_time(now);
        relay.update(now);
        for (Session* s : {host.get(), a.get(), b.get()}) {
            s->update(now);
            SessionEvent e;
            while (s->poll(e)) {}
        }
    }
    CHECK(relay.clients() == 3 && relay.sessions() == 1);
    CHECK(host_t->ready() && a_t->ready() && b_t->ready());
    CHECK(!a->ended() && !b->ended());

    // the relay goes silent: its clients fail after 30 s without an answer
    for (int i = 0; i < 2400; ++i) {
        now += kStep;
        net.set_time(now);
        host_t->poll(now);
    }
    CHECK(host_t->failed());
}

void test_refusals_and_expiry() {
    LoopbackNetwork net(12);
    uint64_t now = 1'000'000;
    RelayConfig rc;
    rc.seed = 9;
    RelayServer relay(net.create(), rc);
    const Address relay_at = relay.transport().local_address();
    auto tick = [&](std::vector<RelayTransport*> ts, int n = 1) {
        for (int i = 0; i < n; ++i) {
            now += kStep;
            net.set_time(now);
            relay.update(now);
            for (RelayTransport* t : ts) {
                t->poll(now);
                Address f;
                uint8_t buf[1500];
                while (t->receive(f, buf, sizeof buf) >= 0) {}
            }
        }
    };

    // a wrong code
    auto h1 = RelayTransport::host(net.create(), relay_at, 1);
    tick({h1.get()}, 3);
    CHECK(h1->ready());
    auto wrong = RelayTransport::join(net.create(), relay_at, h1->code() ^ 0x1234u, 2);
    tick({h1.get(), wrong.get()}, 3);
    CHECK(wrong->failed());

    // an unpadded request: no answer, counted
    auto raw = net.create();
    std::vector<uint8_t> small;
    {
        Writer w(small);
        w.u32(kRelayMagic);
        w.u8(1);
        w.u64(77);
    }
    const uint64_t before = relay.rejected();
    raw->send(relay_at, small.data(), small.size());
    tick({h1.get()}, 2);
    Address f;
    uint8_t buf[512];
    CHECK(raw->receive(f, buf, sizeof buf) < 0);
    CHECK(relay.rejected() == before + 1);

    // another session's host cannot be reached from this one, nor a stranger reach anyone
    auto h2 = RelayTransport::host(net.create(), relay_at, 3);
    auto g1 = RelayTransport::join(net.create(), relay_at, h1->code(), 4);
    g1->set_punching(false);  // (the relay's forwarding rules alone)
    tick({h1.get(), h2.get(), g1.get()}, 3);
    CHECK(h2->ready() && g1->ready() && relay.sessions() == 2);
    const uint8_t hi[3] = {1, 2, 3};
    const uint64_t fwd = relay.forwarded(), rej = relay.rejected();
    CHECK(g1->send(h2->local_address(), hi, 3));  // (the transport sends; the relay drops it)
    CHECK(g1->send(g1->host_address(), hi, 3));   // (same session: delivered)
    std::vector<uint8_t> stranger;
    {
        Writer w(stranger);
        w.u32(kRelayMagic);
        w.u8(6);
        w.u32(1);
        w.bytes(hi, 3);
    }
    raw->send(relay_at, stranger.data(), stranger.size());
    tick({h2.get(), g1.get()}, 1);
    now += kStep;
    net.set_time(now);
    relay.update(now);
    bool h1_got = false;
    while (h1->receive(f, buf, sizeof buf) >= 0) h1_got = h1_got || (f == g1->local_address());
    CHECK(h1_got);
    CHECK(relay.forwarded() == fwd + 1 && relay.rejected() == rej + 2);
    // a direct address goes past the relay (LAN players and a relayed session share one socket): the relay sees nothing
    const uint64_t fwd2 = relay.forwarded();
    CHECK(g1->send(Address::loopback(3), hi, 3));
    CHECK(relay.forwarded() == fwd2);

    // h1 goes silent: after the expiry it and its guest are forgotten, h2's session stays
    tick({h2.get()}, 2000);  // (33 s)
    CHECK(relay.sessions() == 1 && relay.clients() == 1);
    CHECK(h2->ready());
}

// one socket, two ways in: a host registered with a relay is joined by one guest through the relay and by another on the
// LAN, directly at its socket's own address
void test_passthrough() {
    LoopbackNetwork net(13);
    uint64_t now = 1'000'000;
    RelayConfig rc;
    rc.seed = 4;
    RelayServer relay(net.create(), rc);
    auto inner = net.create();
    const Address lan_at = inner->local_address();
    auto ht = RelayTransport::host(std::move(inner), relay.transport().local_address(), 1);
    RelayTransport* host_t = ht.get();
    auto host = Session::host(std::move(ht), config({"Ratchet"}, 1));
    std::vector<Session*> all{host.get()};
    std::unique_ptr<RelayTransport> keep;
    auto frames = [&](int n, RelayTransport* waiting = nullptr) {
        for (int i = 0; i < n; ++i) {
            now += kStep;
            net.set_time(now);
            relay.update(now);
            if (waiting) waiting->poll(now);
            for (Session* x : all) {
                x->update(now);
                SessionEvent e;
                while (x->poll(e)) {}
            }
        }
    };
    frames(10);
    CHECK(host_t->ready());
    auto gt = RelayTransport::join(net.create(), relay.transport().local_address(), host_t->code(), 2);
    RelayTransport* g = gt.get();
    frames(10, g);
    CHECK(g->ready());
    auto by_relay = Session::join(std::move(gt), config({"Clank"}, 2), g->host_address(), now);
    auto on_lan = Session::join(net.create(), config({"Qwark"}, 3), lan_at, now);
    all = {host.get(), by_relay.get(), on_lan.get()};
    frames(60);
    CHECK(by_relay->member() != kNoMember && on_lan->member() != kNoMember);
    CHECK(host->roster().players.size() == 3);
}

// datagrams from any address, as the test writes them
class Scripted final : public Transport {
public:
    std::deque<std::pair<Address, std::vector<uint8_t>>> in;
    size_t sent = 0;
    bool send(const Address&, const uint8_t*, size_t) override { return ++sent > 0; }
    int receive(Address& from, uint8_t* buf, size_t capacity) override {
        if (in.empty()) return -1;
        const auto [a, data] = in.front();
        in.pop_front();
        from = a;
        std::memcpy(buf, data.data(), std::min(capacity, data.size()));
        return static_cast<int>(data.size());
    }
    Address local_address() const override { return Address::ipv4(127, 0, 0, 1, 1); }
};

void test_one_source_cannot_fill_it() {
    auto owned = std::make_unique<Scripted>();
    Scripted& wire = *owned;
    RelayConfig rc;
    rc.seed = 5;
    rc.max_per_source = 3;
    RelayServer relay(std::move(owned), rc);
    auto registers = [&](Address from) {
        std::vector<uint8_t> d;
        Writer w(d);
        w.u32(kRelayMagic);
        w.u8(1);  // REGISTER
        w.u64(from.port);
        d.resize(256);
        wire.in.emplace_back(from, d);
    };
    for (uint16_t port = 1; port <= 10; ++port) registers(Address::ipv4(10, 0, 0, 1, port));
    registers(Address::ipv4(10, 0, 0, 2, 1));
    relay.update(1'000'000);
    CHECK(relay.clients() == 4 && relay.sessions() == 4 && wire.sent == 4);
    // an IPv6 caller has its whole /64
    for (uint16_t i = 1; i <= 10; ++i) registers(Address::parse("[2001:db8::" + std::to_string(i) + "]:5"));
    registers(Address::parse("[2001:db8:0:1::1]:5"));
    relay.update(2'000'000);
    CHECK(relay.clients() == 8);
    // forgotten with the silent clients, so the place is free again
    relay.update(60'000'000);
    CHECK(relay.clients() == 0);
    for (uint16_t port = 1; port <= 10; ++port) registers(Address::ipv4(10, 0, 0, 1, port));
    relay.update(60'000'001);
    CHECK(relay.clients() == 3);
}

}  // namespace

int main() {
    test_one_source_cannot_fill_it();
    test_session_through_relay();
    test_refusals_and_expiry();
    test_passthrough();
    return finish("net_relay");
}
