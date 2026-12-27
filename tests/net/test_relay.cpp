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
    std::vector<std::pair<Address, std::vector<uint8_t>>> out;
    bool send(const Address& to, const uint8_t* data, size_t size) override {
        out.emplace_back(to, std::vector<uint8_t>(data, data + size));
        return true;
    }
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

// a REGISTER (1) or JOIN (3, with a code), with the cookie of a CHALLENGE when it is one
std::vector<uint8_t> request(uint8_t kind, uint64_t nonce, uint32_t code, const std::vector<uint8_t>& challenge = {}) {
    std::vector<uint8_t> d;
    Writer w(d);
    w.u32(kRelayMagic);
    w.u8(kind);
    w.u64(nonce);
    if (kind == 3) w.u32(code);
    if (challenge.size() == 29 && challenge[4] == 13) w.bytes(challenge.data() + 13, 16);
    d.resize(256);
    return d;
}

// one request and, after its CHALLENGE, the same again: the last answer (empty: none)
std::vector<uint8_t> ask(Scripted& wire, RelayServer& relay, uint64_t now, uint8_t kind, const Address& from, uint32_t code = 0,
                         uint64_t nonce = 5) {
    wire.out.clear();
    wire.in.emplace_back(from, request(kind, nonce, code));
    relay.update(now);
    if (wire.out.size() != 1 || wire.out[0].second[4] != 13) return wire.out.empty() ? std::vector<uint8_t>{} : wire.out[0].second;
    const auto challenge = wire.out[0].second;
    wire.out.clear();
    wire.in.emplace_back(from, request(kind, nonce, code, challenge));
    relay.update(now);
    return wire.out.empty() ? std::vector<uint8_t>{} : wire.out[0].second;
}

// a sender's address may be made up: nothing is kept for it until it sends back what only that address received
void test_an_address_is_proven_first() {
    auto owned = std::make_unique<Scripted>();
    Scripted& wire = *owned;
    RelayConfig rc;
    rc.seed = 5;
    RelayServer relay(std::move(owned), rc);
    for (uint32_t i = 0; i < 1000; ++i)
        wire.in.emplace_back(Address::ipv4(10, 0, static_cast<uint8_t>(i >> 8), static_cast<uint8_t>(i), 9), request(1, i, 0));
    relay.update(1'000'000);
    CHECK(relay.clients() == 0 && relay.sessions() == 0 && wire.out.size() == 1000);
    bool smaller = true;
    for (const auto& [to, d] : wire.out) smaller = smaller && d.size() < 256 && d[4] == 13;
    CHECK(smaller);
    // another address's cookie, or one a minute old, is no proof
    const auto cookie = wire.out[7].second;
    wire.in.emplace_back(Address::ipv4(10, 0, 0, 8, 9), request(1, 7, 0, cookie));
    relay.update(1'000'000);
    CHECK(relay.clients() == 0);
    wire.in.emplace_back(Address::ipv4(10, 0, 0, 7, 9), request(1, 7, 0, cookie));
    relay.update(61'000'000);
    CHECK(relay.clients() == 0);
    const auto registered = ask(wire, relay, 61'000'000, 1, Address::ipv4(10, 0, 0, 7, 9));
    CHECK(relay.clients() == 1 && registered.size() > 4 && registered[4] == 2);
}

// a game closed and opened again at once on the same address: registered again, the old session and its guest gone; the new
// nonce alone, without its cookie, changes nothing, and neither does one while the client is in use
void test_opened_again() {
    auto owned = std::make_unique<Scripted>();
    Scripted& wire = *owned;
    RelayConfig rc;
    rc.seed = 6;
    rc.max_per_source = 2;
    RelayServer relay(std::move(owned), rc);
    const Address host = Address::ipv4(10, 0, 0, 1, 7), other = Address::ipv4(10, 0, 1, 1, 7);
    const auto first = ask(wire, relay, 1'000'000, 1, host, 0, 1);
    const auto second = ask(wire, relay, 1'000'000, 1, other, 0, 2);
    CHECK(relay.sessions() == 2 && relay.clients() == 2);
    wire.in.emplace_back(host, request(1, 3, 0));
    relay.update(2'000'000);
    CHECK(relay.sessions() == 2 && relay.clients() == 2);
    for (uint64_t n = 10; n < 15; ++n) {  // (more times than one source may have clients)
        const uint64_t at = 2'000'000 + (n - 10) * 1'000'000;
        const auto again = ask(wire, relay, at, 1, host, 0, n);
        CHECK(again.size() > 4 && again[4] == 2 && again != first);
        CHECK(relay.sessions() == 2 && relay.clients() == 2);
        CHECK(ask(wire, relay, at + 999'999, 1, host, 0, n - 1).empty());  // (the old game's, come late)
        CHECK(ask(wire, relay, at + 999'999, 1, host, 0, 99).empty());
    }
    CHECK(ask(wire, relay, 6'999'999, 1, host, 0, 14).size() > 4);  // (still there)
    relay.update(40'000'000);  // (both silent: nothing left behind)
    CHECK(relay.sessions() == 0 && relay.clients() == 0);
}

// one source that tries codes: after a minute's share it is not answered, not even with a right one
void test_codes_cannot_be_searched() {
    auto owned = std::make_unique<Scripted>();
    Scripted& wire = *owned;
    RelayConfig rc;
    rc.seed = 5;
    rc.max_wrong_codes = 10;
    RelayServer relay(std::move(owned), rc);
    const Address searcher = Address::ipv4(10, 0, 0, 9, 1), friend_ = Address::ipv4(10, 0, 0, 3, 1);
    const auto registered = ask(wire, relay, 1'000'000, 1, Address::ipv4(10, 0, 0, 1, 1));
    CHECK(registered.size() >= 17);
    uint32_t code = 0;
    for (int i = 0; i < 4; ++i) code |= static_cast<uint32_t>(registered[13 + i]) << (8 * i);
    for (uint32_t i = 1; i <= 10; ++i) CHECK(!ask(wire, relay, 1'000'000, 3, searcher, code + i).empty());  // (refused)
    CHECK(ask(wire, relay, 1'000'000, 3, searcher, code + 11).empty());
    CHECK(ask(wire, relay, 1'000'000, 3, searcher, code).empty() && relay.clients() == 1);
    CHECK(!ask(wire, relay, 1'000'000, 3, friend_, code).empty() && relay.clients() == 2);
    // (the host has been silent since: a new one)
    const auto again = ask(wire, relay, 62'000'000, 1, Address::ipv4(10, 0, 0, 1, 1));
    code = 0;
    for (int i = 0; i < 4; ++i) code |= static_cast<uint32_t>(again[13 + i]) << (8 * i);
    const auto joined = ask(wire, relay, 62'000'000, 3, searcher, code);
    CHECK(joined.size() > 4 && joined[4] == 4);
}

void test_one_source_cannot_fill_it() {
    auto owned = std::make_unique<Scripted>();
    Scripted& wire = *owned;
    RelayConfig rc;
    rc.seed = 5;
    rc.max_per_source = 3;
    RelayServer relay(std::move(owned), rc);
    auto registers = [&](Address from) {
        wire.in.emplace_back(from, request(1, from.port, 0));
    };
    // everything sent so far, and again with the cookies that came back
    auto update = [&](uint64_t now) {
        wire.out.clear();
        relay.update(now);
        for (const auto& [to, d] : wire.out) wire.in.emplace_back(to, request(1, to.port, 0, d));
        wire.out.clear();
        relay.update(now);
    };
    for (uint16_t port = 1; port <= 10; ++port) registers(Address::ipv4(10, 0, 0, 1, port));
    registers(Address::ipv4(10, 0, 0, 2, 1));
    update(1'000'000);
    CHECK(relay.clients() == 4 && relay.sessions() == 4 && wire.out.size() == 4);
    // an IPv6 caller has its whole /64
    for (uint16_t i = 1; i <= 10; ++i) registers(Address::parse("[2001:db8::" + std::to_string(i) + "]:5"));
    registers(Address::parse("[2001:db8:0:1::1]:5"));
    update(2'000'000);
    CHECK(relay.clients() == 8);
    // forgotten with the silent clients, so the place is free again
    relay.update(60'000'000);
    CHECK(relay.clients() == 0);
    for (uint16_t port = 1; port <= 10; ++port) registers(Address::ipv4(10, 0, 0, 1, port));
    update(60'000'001);
    CHECK(relay.clients() == 3);
}

// one address has a part of a session's places only
void test_one_source_in_a_session() {
    auto owned = std::make_unique<Scripted>();
    Scripted& wire = *owned;
    RelayConfig rc;
    rc.seed = 5;
    rc.max_clients = 6;
    rc.max_per_source_in_session = 3;
    RelayServer relay(std::move(owned), rc);
    const auto registered = ask(wire, relay, 1'000'000, 1, Address::ipv4(10, 0, 0, 1, 1));
    CHECK(registered.size() >= 17);
    uint32_t code = 0;
    for (int i = 0; i < 4; ++i) code |= static_cast<uint32_t>(registered[13 + i]) << (8 * i);
    auto joins = [&](const Address& from) {
        const auto r = ask(wire, relay, 1'000'000, 3, from, code);
        return r.size() > 4 && r[4] == 4;
    };
    int in = 0;
    for (uint16_t port = 1; port <= 10; ++port) in += joins(Address::ipv4(10, 0, 0, 9, port));
    CHECK(in == 3);
    CHECK(joins(Address::ipv4(10, 0, 0, 1, 2)));  // (the host's own house: the host is not counted)
    CHECK(joins(Address::ipv4(10, 0, 0, 3, 1)));
    CHECK(!joins(Address::ipv4(10, 0, 0, 4, 1)) && relay.clients() == 6);  // (full)
}

// the relay introduces the host and a guest, whichever asks, and nobody else: two guests never learn each other's address
void test_only_host_and_guest_are_introduced() {
    auto owned = std::make_unique<Scripted>();
    Scripted& wire = *owned;
    RelayConfig rc;
    rc.seed = 5;
    RelayServer relay(std::move(owned), rc);
    const auto word = [](const std::vector<uint8_t>& d, size_t at) {
        uint32_t v = 0;
        for (size_t i = 0; i < 4 && at + i < d.size(); ++i) v |= static_cast<uint32_t>(d[at + i]) << (8 * i);
        return v;
    };
    const Address host = Address::ipv4(10, 0, 0, 1, 1), one = Address::ipv4(10, 0, 0, 2, 1), two = Address::ipv4(10, 0, 0, 3, 1);
    const Address elsewhere = Address::ipv4(10, 0, 0, 4, 1);
    const auto registered = ask(wire, relay, 1'000'000, 1, host);
    const uint32_t code = word(registered, 13), host_id = word(registered, 17);
    const uint32_t one_id = word(ask(wire, relay, 1'000'000, 3, one, code), 13);
    const uint32_t two_id = word(ask(wire, relay, 1'000'000, 3, two, code), 13);
    const uint32_t other_host_id = word(ask(wire, relay, 1'000'000, 1, elsewhere), 17);
    CHECK(relay.clients() == 4 && relay.sessions() == 2);
    // who is told something when `from` asks for `id`
    const auto told = [&](const Address& from, uint32_t id) {
        std::vector<uint8_t> d;
        Writer w(d);
        w.u32(kRelayMagic);
        w.u8(8);
        w.u32(id);
        d.resize(256);
        wire.out.clear();
        wire.in.emplace_back(from, d);
        relay.update(1'000'000);
        std::vector<Address> to;
        for (const auto& sent : wire.out) to.push_back(sent.first);
        return to;
    };
    CHECK((told(one, host_id) == std::vector<Address>{one, host}));
    CHECK((told(host, two_id) == std::vector<Address>{host, two}));
    const uint64_t rejected = relay.rejected();
    CHECK(told(one, two_id).empty() && told(two, one_id).empty());
    CHECK(told(one, other_host_id).empty());  // (another session's host)
    CHECK(relay.rejected() == rejected + 3);
}

}  // namespace

int main() {
    test_only_host_and_guest_are_introduced();
    test_opened_again();
    test_an_address_is_proven_first();
    test_codes_cannot_be_searched();
    test_one_source_cannot_fill_it();
    test_one_source_in_a_session();
    test_session_through_relay();
    test_refusals_and_expiry();
    test_passthrough();
    return finish("net_relay");
}
