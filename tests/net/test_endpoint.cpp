// rac/net/endpoint.h on the simulated network: the handshake and its refusals, each channel's promise under loss,
// duplicates and reordering, unknown messages, timeouts, closing, LAN discovery, two peers connecting to each other, and
// datagrams that are garbage or damaged copies of real ones.
#include <rac/net/endpoint.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;  // a 60 Hz frame
constexpr uint32_t kType = kFirstGameMessageType;

// a transport that keeps a copy of everything sent (the fuzzer's seeds)
class Recording final : public Transport {
public:
    explicit Recording(std::unique_ptr<Transport> t) : t_(std::move(t)) {}
    bool send(const Address& to, const uint8_t* data, size_t size) override {
        sent.emplace_back(data, data + size);
        return t_->send(to, data, size);
    }
    int receive(Address& from, uint8_t* buf, size_t capacity) override { return t_->receive(from, buf, capacity); }
    Address local_address() const override { return t_->local_address(); }
    std::vector<std::vector<uint8_t>> sent;

private:
    std::unique_ptr<Transport> t_;
};

Hello make_hello(std::vector<Capability> caps = {}) {
    Hello h;
    h.game_id = 3;
    h.build = "test-build";
    h.capabilities = std::move(caps);
    return h;
}

EndpointConfig server_config(uint64_t seed = 11) {
    EndpointConfig c;
    c.hello = make_hello({{"engine.lockstep", 2, false}});
    c.listen = true;
    c.seed = seed;
    c.info = {'a', 'r', 'e', 'n', 'a'};
    return c;
}

EndpointConfig client_config(uint64_t seed = 22) {
    EndpointConfig c;
    c.hello = make_hello({{"engine.lockstep", 1, false}});
    c.seed = seed;
    return c;
}

struct World {
    LoopbackNetwork net;
    uint64_t now = 1'000'000;
    std::vector<Endpoint*> eps;
    explicit World(uint64_t seed = 1) : net(seed) {}
    void step(int frames = 1) {
        for (int i = 0; i < frames; ++i) {
            now += kStep;
            net.set_time(now);
            for (Endpoint* e : eps) e->update(now);
        }
    }
};

std::vector<Event> drain(Endpoint& e) {
    std::vector<Event> out;
    Event ev;
    while (e.poll(ev)) out.push_back(std::move(ev));
    return out;
}

PeerId connect_pair(World& w, Endpoint& server, Endpoint& client, PeerId& on_server) {
    const PeerId p = client.connect(server.transport().local_address(), w.now);
    on_server = kNoPeer;
    for (int i = 0; i < 300 && !(client.connected(p) && on_server != kNoPeer); ++i) {
        w.step();
        for (const Event& e : drain(server))
            if (e.kind == Event::Kind::kConnected) on_server = e.peer;
        drain(client);
    }
    return p;
}

void test_connect() {
    World w;
    Endpoint server(w.net.create(), server_config());
    Endpoint client(w.net.create(), client_config());
    CHECK(server.valid() && client.valid());
    w.eps = {&server, &client};
    PeerId s_peer;
    const PeerId c_peer = connect_pair(w, server, client, s_peer);
    CHECK(client.connected(c_peer));
    CHECK(server.connected(s_peer));
    CHECK(client.negotiation(c_peer) && client.negotiation(c_peer)->version_of("engine.lockstep") == 1);
    CHECK(server.negotiation(s_peer) && server.negotiation(s_peer)->version_of("engine.lockstep") == 1);
    CHECK(server.remote_hello(s_peer)->build == "test-build");
    // a message each way
    const char hi[] = "hi";
    CHECK(client.send(c_peer, Channel::kReliable, kType, hi, 2));
    CHECK(server.send(s_peer, Channel::kUnreliable, kType + 1, hi, 1));
    CHECK(!client.send(c_peer, Channel::kReliable, kType, nullptr, kMaxMessageSize + 1));
    CHECK(!client.send(999, Channel::kReliable, kType, hi, 2));
    w.step(3);
    auto se = drain(server), ce = drain(client);
    CHECK(se.size() == 1 && se[0].type == kType && se[0].data.size() == 2 && se[0].channel == Channel::kReliable);
    CHECK(ce.size() == 1 && ce[0].type == kType + 1 && ce[0].data.size() == 1);
    // keepalives hold an idle connection open well past the timeout
    w.step(600);
    CHECK(client.connected(c_peer) && server.connected(s_peer));
    CHECK(client.stats(c_peer)->rtt_us > 0);
}

void test_refusals() {
    {  // another game
        World w;
        Endpoint server(w.net.create(), server_config());
        EndpointConfig cc = client_config();
        cc.hello.game_id = 4;
        Endpoint client(w.net.create(), cc);
        w.eps = {&server, &client};
        const PeerId p = client.connect(server.transport().local_address(), w.now);
        w.step(20);
        auto ev = drain(client);
        CHECK(ev.size() == 1 && ev[0].kind == Event::Kind::kDisconnected && ev[0].reason == Reason::kGame && ev[0].peer == p);
        CHECK(drain(server).empty());
    }
    {  // a required capability: the refusal names it
        World w;
        EndpointConfig sc = server_config();
        sc.hello.capabilities.push_back({"sim:1234", 1, true});
        Endpoint server(w.net.create(), sc);
        Endpoint client(w.net.create(), client_config());
        w.eps = {&server, &client};
        client.connect(server.transport().local_address(), w.now);
        w.step(20);
        auto ev = drain(client);
        CHECK(ev.size() == 1 && ev[0].reason == Reason::kCapability && ev[0].detail == "sim:1234");
    }
    {  // not listening; full; the accept hook
        World w;
        EndpointConfig sc = server_config();
        sc.max_peers = 1;
        sc.accept = [](const Address&, const Hello& h) { return h.build != "banned"; };
        Endpoint server(w.net.create(), sc);
        Endpoint deaf(w.net.create(), client_config(5));
        Endpoint a(w.net.create(), client_config(6)), b(w.net.create(), client_config(7));
        EndpointConfig bc = client_config(8);
        bc.hello.build = "banned";
        Endpoint banned(w.net.create(), bc);
        w.eps = {&server, &deaf, &a, &b, &banned};
        a.connect(deaf.transport().local_address(), w.now);
        w.step(20);
        auto ev = drain(a);
        CHECK(ev.size() == 1 && ev[0].reason == Reason::kNotListening);
        banned.connect(server.transport().local_address(), w.now);
        w.step(20);
        ev = drain(banned);
        CHECK(ev.size() == 1 && ev[0].reason == Reason::kRejected);
        PeerId sp;
        connect_pair(w, server, a, sp);
        CHECK(sp != kNoPeer);
        b.connect(server.transport().local_address(), w.now);
        w.step(20);
        ev = drain(b);
        CHECK(ev.size() == 1 && ev[0].reason == Reason::kFull);
    }
    {  // the vet hook: a host refuses with the game's detail; a guest drops a host its own check refuses, with its detail
        World w;
        EndpointConfig sc = server_config();
        sc.vet = [](const Hello& h) { return h.build == "pal-1" ? std::string("disc:pal-1") : std::string(); };
        Endpoint server(w.net.create(), sc);
        EndpointConfig pc = client_config(5);
        pc.hello.build = "pal-1";
        Endpoint pal(w.net.create(), pc);
        EndpointConfig fc = client_config(6);
        fc.vet = [](const Hello& h) { return h.build == server_config().hello.build ? std::string("host:no") : std::string(); };
        Endpoint fussy(w.net.create(), fc);
        Endpoint fine(w.net.create(), client_config(7));
        w.eps = {&server, &pal, &fussy, &fine};
        pal.connect(server.transport().local_address(), w.now);
        w.step(20);
        auto ev = drain(pal);
        CHECK(ev.size() == 1 && ev[0].reason == Reason::kRejected && ev[0].detail == "disc:pal-1");
        fussy.connect(server.transport().local_address(), w.now);
        w.step(20);
        ev = drain(fussy);
        CHECK(!ev.empty() && ev.back().reason == Reason::kRejected && ev.back().detail == "host:no");
        CHECK(fussy.peers().empty());
        PeerId sp;
        connect_pair(w, server, fine, sp);
        CHECK(sp != kNoPeer);
    }
    {  // a client of protocol 2: refused by version, read from the frozen prefix
        World w;
        Endpoint server(w.net.create(), server_config());
        auto raw = w.net.create();
        w.eps = {&server};
        std::vector<uint8_t> buf;
        Writer wr(buf);
        wr.u32(kMagic);
        wr.u8(static_cast<uint8_t>(PacketKind::kConnect));
        wr.u16(kProtocolMajor + 1);
        wr.u16(0);
        wr.u64(42);
        wr.bytes("a layout of a later protocol", 28);
        buf.resize(kMinConnectSize);
        raw->send(server.transport().local_address(), buf.data(), buf.size());
        w.step();
        uint8_t in[kMaxPacketSize];
        Address from;
        const int n = raw->receive(from, in, sizeof in);
        CHECK(n > 0);
        Reader r(in, static_cast<size_t>(n));
        CHECK(r.u32() == kMagic && r.u8() == static_cast<uint8_t>(PacketKind::kRefuse));
        CHECK(r.u64() == 42 && r.u16() == kProtocolMajor);
        r.u16();
        CHECK(r.u8() == static_cast<uint8_t>(Reason::kVersion));
        CHECK(static_cast<size_t>(n) < kMinConnectSize);  // (smaller than the request)
        // an unpadded request gets nothing back
        buf.resize(100);
        raw->send(server.transport().local_address(), buf.data(), buf.size());
        w.step();
        CHECK(raw->receive(from, in, sizeof in) < 0);
    }
}

// the channels' promises on a bad network, both ways at once
void test_bad_network(uint64_t seed) {
    World w(seed);
    w.net.set_conditions({30'000, 40'000, 0.2, 0.1});  // 30 ms + up to 40 ms jitter, 20% lost, 10% doubled
    Endpoint server(w.net.create(), server_config(seed + 1));
    Endpoint client(w.net.create(), client_config(seed + 2));
    w.eps = {&server, &client};
    PeerId sp;
    const PeerId cp = connect_pair(w, server, client, sp);
    CHECK(client.connected(cp) && server.connected(sp));
    const uint32_t kCount = 3000;
    uint32_t sent_c = 0, sent_s = 0;
    uint32_t next_c = 0, next_s = 0;  // the reliable ones expected next, each side
    int seq_last = -1;
    uint32_t seq_got = 0, unrel_got = 0;
    bool order_ok = true, seq_ok = true;
    for (int frame = 0; frame < 4000; ++frame) {
        for (int k = 0; k < 2 && sent_c < kCount; ++k, ++sent_c) {
            uint8_t m[8];
            std::memcpy(m, &sent_c, 4);
            std::memset(m + 4, static_cast<int>(sent_c & 0xff), 4);
            client.send(cp, Channel::kReliable, kType, m, sizeof m);
        }
        for (int k = 0; k < 2 && sent_s < kCount; ++k, ++sent_s)
            server.send(sp, Channel::kReliable, kType, &sent_s, 4);
        const uint32_t f = static_cast<uint32_t>(frame);
        client.send(cp, Channel::kSequenced, kType + 5, &f, 4);
        client.send(cp, Channel::kUnreliable, kType + 6, &f, 4);
        w.step();
        for (const Event& e : drain(server)) {
            if (e.kind != Event::Kind::kMessage) continue;
            uint32_t v;
            std::memcpy(&v, e.data.data(), 4);
            if (e.type == kType) {
                if (v != next_c || e.data.size() != 8 || e.data[7] != (v & 0xff)) order_ok = false;
                ++next_c;
            } else if (e.type == kType + 5) {
                if (static_cast<int>(v) <= seq_last) seq_ok = false;
                seq_last = static_cast<int>(v);
                ++seq_got;
            } else if (e.type == kType + 6) {
                ++unrel_got;
            }
        }
        for (const Event& e : drain(client)) {
            if (e.kind != Event::Kind::kMessage) continue;
            uint32_t v;
            std::memcpy(&v, e.data.data(), 4);
            if (v != next_s) order_ok = false;
            ++next_s;
        }
        if (next_c == kCount && next_s == kCount && frame > 1600) break;
    }
    CHECK(order_ok);
    CHECK(next_c == kCount);
    CHECK(next_s == kCount);
    CHECK(seq_ok);
    CHECK(seq_got > 1000);    // (most arrive: 20% lost, older ones dropped)
    CHECK(unrel_got > 1000);
    CHECK(unrel_got < 4000);  // (never duplicated)
    CHECK(client.stats(cp)->messages_resent > 0);
    CHECK(client.stats(cp)->packets_duplicate + server.stats(sp)->packets_duplicate > 0);
    CHECK(client.stats(cp)->reliable_pending == 0);
}

void test_unknown_messages() {
    World w;
    Endpoint server(w.net.create(), server_config());
    Endpoint client(w.net.create(), client_config());
    w.eps = {&server, &client};
    PeerId sp;
    const PeerId cp = connect_pair(w, server, client, sp);
    const uint8_t x = 1;
    client.send(cp, Channel::kReliable, 7, &x, 1);  // an engine type this build does not know: counted, skipped
    client.send(cp, Channel::kReliable, kType + 99, &x, 1);
    w.step(5);
    auto ev = drain(server);
    CHECK(ev.size() == 1 && ev[0].type == kType + 99);
    CHECK(server.stats(sp)->messages_unknown == 1);
}

void test_timeout_and_close() {
    World w;
    Endpoint server(w.net.create(), server_config());
    Endpoint client(w.net.create(), client_config());
    w.eps = {&server, &client};
    PeerId sp;
    PeerId cp = connect_pair(w, server, client, sp);
    // the client closes: the server is told
    client.disconnect(cp, w.now);
    auto ce = drain(client);
    CHECK(ce.size() == 1 && ce[0].reason == Reason::kLocalClose);
    w.step(3);
    auto se = drain(server);
    CHECK(se.size() == 1 && se[0].kind == Event::Kind::kDisconnected && se[0].reason == Reason::kRemoteClose);
    // again; then the client goes silent (removed from the world): the server times out
    cp = connect_pair(w, server, client, sp);
    CHECK(server.connected(sp));
    w.eps = {&server};
    w.step(static_cast<int>(server.config().timeout_us / kStep) + 5);
    se = drain(server);
    CHECK(se.size() == 1 && se[0].reason == Reason::kTimeout);
    CHECK(server.peers().empty());
    // a connect to nobody times out
    World w2;
    Endpoint lone(w2.net.create(), client_config());
    w2.eps = {&lone};
    lone.connect(Address::loopback(77), w2.now);
    w2.step(400);
    auto le = drain(lone);
    CHECK(le.size() == 1 && le[0].reason == Reason::kTimeout);
}

void test_discovery() {
    World w;
    Endpoint server(w.net.create(), server_config());
    EndpointConfig other = server_config(12);
    other.hello.game_id = 1;  // another game's server: silent
    Endpoint server2(w.net.create(), other);
    EndpointConfig hidden = server_config(13);
    hidden.discoverable = false;
    Endpoint server3(w.net.create(), hidden);
    Endpoint client(w.net.create(), client_config());
    w.eps = {&server, &server2, &server3, &client};
    client.discover(LoopbackNetwork::broadcast(), w.now);
    w.step(3);
    auto ev = drain(client);
    CHECK(ev.size() == 1);
    if (!ev.empty()) {
        CHECK(ev[0].kind == Event::Kind::kServerFound);
        CHECK(ev[0].address == server.transport().local_address());
        CHECK(ev[0].game_id == 3 && ev[0].build == "test-build" && ev[0].protocol_major == kProtocolMajor);
        CHECK(ev[0].data == std::vector<uint8_t>({'a', 'r', 'e', 'n', 'a'}));
        CHECK(ev[0].max_peers == 32);
    }
}

void test_peer_to_peer() {
    // two listening peers connect to each other at the same moment: one connection remains, both see it
    World w;
    EndpointConfig ac = server_config(31), bc = server_config(32);
    Endpoint a(w.net.create(), ac), b(w.net.create(), bc);
    w.eps = {&a, &b};
    a.connect(b.transport().local_address(), w.now);
    b.connect(a.transport().local_address(), w.now);
    w.step(30);
    drain(a);
    drain(b);
    CHECK(a.peers().size() == 1 && b.peers().size() == 1);
    if (a.peers().size() == 1 && b.peers().size() == 1) {
        const uint8_t x = 9;
        CHECK(a.send(a.peers()[0], Channel::kReliable, kType, &x, 1));
        CHECK(b.send(b.peers()[0], Channel::kReliable, kType, &x, 1));
        w.step(5);
        auto ea = drain(a), eb = drain(b);
        CHECK(ea.size() == 1 && eb.size() == 1);
    }
}

void test_garbage(uint64_t seed) {
    // random datagrams and damaged copies of real packets: no crash, nothing delivered that was not sent, and the real
    // connection goes on
    World w(seed);
    auto rec_server = std::make_unique<Recording>(w.net.create());
    Recording* rs = rec_server.get();
    Endpoint server(std::move(rec_server), server_config());
    auto rec_client = std::make_unique<Recording>(w.net.create());
    Recording* rc = rec_client.get();
    Endpoint client(std::move(rec_client), client_config());
    w.eps = {&server, &client};
    PeerId sp;
    const PeerId cp = connect_pair(w, server, client, sp);
    for (int i = 0; i < 50; ++i) {
        const uint32_t v = static_cast<uint32_t>(i);
        client.send(cp, Channel::kReliable, kType, &v, 4);
        server.send(sp, Channel::kSequenced, kType, &v, 4);
        w.step();
    }
    drain(server);
    drain(client);
    std::vector<std::vector<uint8_t>> seeds = rs->sent;
    seeds.insert(seeds.end(), rc->sent.begin(), rc->sent.end());
    auto attacker = w.net.create();
    uint64_t r = seed * 0x9e3779b97f4a7c15ull + 1;
    auto rnd = [&] {
        r ^= r << 13;
        r ^= r >> 7;
        r ^= r << 17;
        return r;
    };
    const Address targets[] = {server.transport().local_address(), client.transport().local_address()};
    for (int i = 0; i < 20000; ++i) {
        std::vector<uint8_t> d;
        if (rnd() % 4 == 0) {
            d.resize(rnd() % (kMaxPacketSize + 50));
            for (auto& b : d) b = static_cast<uint8_t>(rnd());
            if (d.size() >= 5 && rnd() % 2) {  // past the magic
                std::memcpy(d.data(), &kMagic, 4);
                d[4] = static_cast<uint8_t>(1 + rnd() % 10);
            }
        } else {
            d = seeds[rnd() % seeds.size()];
            const int flips = 1 + static_cast<int>(rnd() % 6);
            for (int k = 0; k < flips && !d.empty(); ++k) d[rnd() % d.size()] ^= static_cast<uint8_t>(1u << (rnd() % 8));
            if (rnd() % 5 == 0 && !d.empty()) d.resize(rnd() % d.size());
        }
        attacker->send(targets[rnd() % 2], d.data(), d.size());
        if (i % 50 == 0) w.step();
    }
    w.step(5);
    // (a damaged packet from the attacker's address is never taken for the peer's: other address, no connection)
    for (const Event& e : drain(server)) CHECK(e.kind != Event::Kind::kMessage || e.peer == sp);
    drain(client);
    CHECK(server.rejected_datagrams() > 0);
    CHECK(client.connected(cp) && server.connected(sp));
    const uint32_t v = 12345;
    client.send(cp, Channel::kReliable, kType + 2, &v, 4);
    w.step(5);
    auto ev = drain(server);
    CHECK(ev.size() == 1 && ev[0].type == kType + 2);
}

void test_replayed_from_peer_address() {
    // damaged copies of the peer's own packets, arriving from the peer's address (a hostile network on the path): the
    // endpoint drops what does not parse; what parses is a real packet's copy, deduplicated
    World w(9);
    auto rec_client = std::make_unique<Recording>(w.net.create());
    Recording* rc = rec_client.get();
    Endpoint server(w.net.create(), server_config());
    Endpoint client(std::move(rec_client), client_config());
    w.eps = {&server, &client};
    PeerId sp;
    const PeerId cp = connect_pair(w, server, client, sp);
    for (uint32_t i = 0; i < 20; ++i) {
        client.send(cp, Channel::kReliable, kType, &i, 4);
        w.step();
    }
    w.step(2);
    uint32_t got = 0;
    for (const Event& e : drain(server))
        if (e.kind == Event::Kind::kMessage) ++got;
    CHECK(got == 20);
    // replay every packet the client sent, untouched, through the client's own transport: all are copies
    const auto copies = rc->sent;
    for (const auto& d : copies) client.transport().send(server.transport().local_address(), d.data(), d.size());
    w.step(3);
    got = 0;
    for (const Event& e : drain(server))
        if (e.kind == Event::Kind::kMessage) ++got;
    CHECK(got == 0);
    CHECK(server.connected(sp));
}

// a packet recorded early and sent again once the 16-bit sequence has gone half way round looks new to it: the 64-bit counter
// must refuse it, or everything after it looks old
void test_replayed_after_the_wrap() {
    World w(19);
    auto rec = std::make_unique<Recording>(w.net.create());
    Recording* rc = rec.get();
    Endpoint server(w.net.create(), server_config());
    Endpoint client(std::move(rec), client_config());
    w.eps = {&server, &client};
    PeerId sp;
    const PeerId cp = connect_pair(w, server, client, sp);
    uint32_t sent = 0, got = 0;
    auto play = [&](int frames) {
        for (int i = 0; i < frames; ++i) {
            client.send(cp, Channel::kUnreliable, kType, &sent, 4);
            ++sent;
            w.step();
            for (const Event& e : drain(server)) got += e.kind == Event::Kind::kMessage;
            drain(client);
        }
    };
    play(30);
    const auto old = rc->sent;
    rc->sent.clear();
    while (client.stats(cp)->packets_sent < 40'000) {
        play(1000);
        rc->sent.clear();
    }
    play(5);
    CHECK(got + 2 >= sent);
    const uint32_t before = got, sent_before = sent;
    for (const auto& d : old) client.transport().send(server.transport().local_address(), d.data(), d.size());
    play(60);
    CHECK(got - before >= 58 && got - before <= sent - sent_before + 2);  // the new ones, none of the old
    CHECK(server.connected(sp) && client.connected(cp));

    // nor do copies keep a connection alive whose other side has gone
    w.eps = {&server};
    for (int i = 0; i < 400 && server.connected(sp); ++i) {
        client.transport().send(server.transport().local_address(), old.back().data(), old.back().size());
        w.step();
    }
    CHECK(!server.connected(sp));
}

// a peer that makes up message types: what it may leave behind is bounded, and the types in use go on
void test_made_up_types() {
    World w(23);
    EndpointConfig hostile = client_config();
    hostile.max_sequenced_types = 100'000;
    EndpointConfig sc = server_config();
    sc.max_sequenced_types = 16;
    Endpoint server(w.net.create(), sc);
    Endpoint client(w.net.create(), hostile);
    w.eps = {&server, &client};
    PeerId sp;
    const PeerId cp = connect_pair(w, server, client, sp);
    const uint8_t x = 1;
    client.send(cp, Channel::kSequenced, kType, &x, 1);
    w.step(3);
    size_t got = 0;
    for (const Event& e : drain(server)) got += e.kind == Event::Kind::kMessage;
    CHECK(got == 1);
    for (uint32_t i = 1; i <= 1000; ++i) {
        client.send(cp, Channel::kSequenced, kType + i, &x, 1);
        if (i % 50 == 0) w.step();
    }
    w.step(3);
    got = 0;
    for (const Event& e : drain(server)) got += e.kind == Event::Kind::kMessage;
    CHECK(got == 15 && server.stats(sp)->messages_unknown == 985);
    client.send(cp, Channel::kSequenced, kType, &x, 1);
    w.step(3);
    CHECK(drain(server).size() == 1);
    // and one that keeps to the limit is told when it sends
    for (uint32_t i = 0; i < 16; ++i) CHECK(server.send(sp, Channel::kSequenced, kType + i, &x, 1));
    CHECK(!server.send(sp, Channel::kSequenced, kType + 16, &x, 1) && server.send(sp, Channel::kSequenced, kType, &x, 1));
}

// what passes between two endpoints, changed on the way: a hostile relay
class Meddling final : public Transport {
public:
    Meddling(std::unique_ptr<Transport> t, std::function<void(std::vector<uint8_t>&)> change)
        : t_(std::move(t)), change_(std::move(change)) {}
    bool send(const Address& to, const uint8_t* data, size_t size) override {
        std::vector<uint8_t> d(data, data + size);
        change_(d);
        return t_->send(to, d.data(), d.size());
    }
    int receive(Address& from, uint8_t* buf, size_t capacity) override { return t_->receive(from, buf, capacity); }
    Address local_address() const override { return t_->local_address(); }

private:
    std::unique_ptr<Transport> t_;
    std::function<void(std::vector<uint8_t>&)> change_;
};

void test_host_key() {
    // expected: the key the guest was given; change: what happens to the host's datagrams. The guest's end, when it has one
    auto join = [](const std::optional<HostKey>& expected, std::function<void(std::vector<uint8_t>&)> change, bool& connected) {
        World w(29);
        Endpoint server(std::make_unique<Meddling>(w.net.create(), std::move(change)), server_config());
        EndpointConfig cc = client_config();
        cc.host_key = expected;
        Endpoint client(w.net.create(), cc);
        CHECK(client.valid());
        w.eps = {&server, &client};
        const PeerId p = client.connect(server.transport().local_address(), w.now);
        std::string why;
        connected = false;
        for (int i = 0; i < 400; ++i) {
            w.step();
            connected = connected || client.connected(p);
            for (const Event& e : drain(client))
                if (e.kind == Event::Kind::kDisconnected) why = e.detail;
        }
        return why;
    };
    const auto honest = [](std::vector<uint8_t>&) {};
    LoopbackNetwork net;
    const HostKey right = Endpoint(net.create(), server_config()).host_key();  // (the seed's, so the same as in join)
    const HostKey other = Endpoint(net.create(), server_config(12)).host_key();
    CHECK(right != other);
    bool connected;
    join(right, honest, connected);
    CHECK(connected);
    join(std::nullopt, honest, connected);
    CHECK(connected);
    CHECK(join(other, honest, connected).find("is not the host") != std::string::npos && !connected);

    // ACCEPT (kind 4) changed anywhere after the nonce: the connection id, the handshake key, the Hello, the key, the proof
    size_t accept = 0;
    join(right, [&](std::vector<uint8_t>& d) { if (d[4] == 4) accept = d.size(); }, connected);
    CHECK(accept > 13 + 4 + 32 + 64);
    for (size_t at = 13; at < accept; ++at) {
        join(right, [at](std::vector<uint8_t>& d) { if (d[4] == 4) d[at] ^= 1; }, connected);
        CHECK(!connected);
    }
    // an ACCEPT without its end: a host of before the key, or somebody who cut it
    CHECK(join(right, [&](std::vector<uint8_t>& d) { if (d[4] == 4) d.resize(accept - 64); }, connected).find("is not the host") !=
              std::string::npos && !connected);
    join(std::nullopt, [&](std::vector<uint8_t>& d) { if (d[4] == 4) d.resize(accept - 64); }, connected);
    CHECK(connected);

    // what a relay would do: answer itself, with its own handshake key and the host's public key
    World w(30);
    EndpointConfig liar = server_config(77);
    Endpoint relay(std::make_unique<Meddling>(w.net.create(), [&](std::vector<uint8_t>& d) {
                       if (d[4] == 4) std::copy(right.begin(), right.end(), d.end() - 64);
                   }), liar);
    EndpointConfig cc = client_config();
    cc.host_key = right;
    Endpoint client(w.net.create(), cc);
    w.eps = {&relay, &client};
    const PeerId p = client.connect(relay.transport().local_address(), w.now);
    for (int i = 0; i < 400; ++i) {
        w.step();
        CHECK(!client.connected(p));
    }
}

void test_blocks(uint64_t seed) {
    // blocks of 0 bytes, one piece, many pieces and 2 MiB, between ordinary reliable messages, on a bad network: each
    // delivered whole, intact, in its place in the order
    World w(seed);
    w.net.set_conditions({20'000, 20'000, 0.1, 0.05});
    Endpoint server(w.net.create(), server_config(seed + 1));
    Endpoint client(w.net.create(), client_config(seed + 2));
    w.eps = {&server, &client};
    PeerId sp;
    const PeerId cp = connect_pair(w, server, client, sp);
    CHECK(client.negotiation(cp) && client.negotiation(cp)->version_of(kCapabilityBlock) == 1);
    const size_t sizes[] = {0, 100, 1012, 1013, 50'000, 2u << 20};
    uint32_t marker = 0;
    for (size_t n : sizes) {
        std::vector<uint8_t> b(n);
        for (size_t i = 0; i < n; ++i) b[i] = static_cast<uint8_t>((i * 31 + n) >> 3);
        CHECK(client.send_block(cp, kType + 1, b.data(), b.size()));
        CHECK(client.send(cp, Channel::kReliable, kType, &marker, 4));
        ++marker;
    }
    CHECK(!client.send_block(cp, kType, nullptr, kMaxBlockSize + 1));
    CHECK(!client.send_block(cp, 5, nullptr, 0));  // (an engine type)
    size_t next_block = 0;
    uint32_t next_marker = 0;
    bool ok = true;
    for (int frame = 0; frame < 6000 && next_marker < marker; ++frame) {
        w.step();
        for (const Event& e : drain(server)) {
            if (e.kind != Event::Kind::kMessage) continue;
            if (e.type == kType + 1) {
                // a block comes before the marker sent after it
                if (next_block != next_marker || next_block >= 6) {
                    ok = false;
                    continue;
                }
                const size_t n = sizes[next_block++];
                if (e.data.size() != n) ok = false;
                for (size_t i = 0; i < n && ok; ++i)
                    if (e.data[i] != static_cast<uint8_t>((i * 31 + n) >> 3)) ok = false;
            } else if (e.type == kType) {
                uint32_t v;
                std::memcpy(&v, e.data.data(), 4);
                if (v != next_marker || next_block != next_marker + 1) ok = false;
                ++next_marker;
            }
        }
        drain(client);
    }
    CHECK(ok);
    CHECK(next_block == 6 && next_marker == marker);
    CHECK(server.stats(sp)->messages_unknown == 0);
}

// A block to a peer that receives seldom into a small queue (rac1's windowed join, docs/online.md 9.18): the sender
// updates every 16 ms, the receiver every `recv_every_us`, its queue holds `limit` datagrams (an OS socket buffer). The
// block must arrive within `deadline_us`, and so must an ordinary message after it.
void test_block_to_slow_receiver(uint64_t seed, size_t size, size_t limit, uint64_t recv_every_us, double loss,
                                 uint64_t deadline_us, uint64_t send_every_us = 16'000, bool older_client = false) {
    World w(seed);
    Endpoint server(w.net.create(), server_config(seed + 1));
    EndpointConfig cc = client_config(seed + 2);
    if (older_client) cc.hello.capabilities.push_back({kCapabilityCumulativeAck, 0, false});  // (a peer from before it)
    Endpoint client(w.net.create(), cc);
    w.eps = {&server, &client};
    PeerId sp;
    const PeerId cp = connect_pair(w, server, client, sp);
    CHECK(cp != kNoPeer && sp != kNoPeer);
    CHECK((client.negotiation(cp)->version_of(kCapabilityCumulativeAck) != 0) == !older_client);
    LinkConditions c;
    c.latency_us = 200;
    c.loss = loss;
    c.queue_limit = limit;
    w.net.set_conditions(c);
    std::vector<uint8_t> b(size);
    for (size_t i = 0; i < size; ++i) b[i] = static_cast<uint8_t>(i * 7 + (i >> 11));
    CHECK(client.send_block(cp, kType + 1, b.data(), b.size()));
    const uint32_t marker = 77;
    CHECK(client.send(cp, Channel::kReliable, kType, &marker, 4));
    const uint64_t start = w.now;
    uint64_t next_recv = w.now, got_block_at = 0, got_marker_at = 0;
    bool ok = true;
    while (w.now - start < deadline_us && got_marker_at == 0) {
        w.now += 1'000;
        w.net.set_time(w.now);
        if ((w.now - start) % send_every_us == 0) client.update(w.now);
        if (w.now >= next_recv) {
            const uint32_t tick = static_cast<uint32_t>(w.now / 1000);  // (the host's own traffic: two packets a frame)
            server.send(sp, Channel::kUnreliable, kType + 2, &tick, 4);
            server.update(w.now);
            server.send(sp, Channel::kUnreliable, kType + 2, &tick, 4);
            server.update(w.now);
            next_recv = w.now + recv_every_us;
            for (const Event& e : drain(server)) {
                if (e.kind == Event::Kind::kDisconnected) ok = false;
                if (e.kind != Event::Kind::kMessage) continue;
                if (e.type == kType + 1) {
                    got_block_at = w.now;
                    if (e.data != b) ok = false;
                } else if (e.type == kType) {
                    got_marker_at = w.now;
                    if (got_block_at == 0) ok = false;
                }
            }
        }
        for (const Event& e : drain(client))
            if (e.kind == Event::Kind::kDisconnected) ok = false;
    }
    const PeerStats* st = client.stats(cp);
    std::printf("  block %zu bytes, queue %zu, receiver every %llu ms, loss %.2f: %s after %llu ms (resent %llu, packets sent %llu, "
                "acked %llu, overflowed %llu)\n", size, limit, static_cast<unsigned long long>(recv_every_us / 1000), loss,
                got_marker_at ? "delivered" : "NOT delivered",
                static_cast<unsigned long long>(((got_marker_at ? got_marker_at : w.now) - start) / 1000),
                st ? static_cast<unsigned long long>(st->messages_resent) : 0ull, st ? static_cast<unsigned long long>(st->packets_sent) : 0ull,
                st ? static_cast<unsigned long long>(st->packets_acked) : 0ull, static_cast<unsigned long long>(w.net.overflowed()));
    CHECK(ok);
    CHECK(got_marker_at != 0);
}

void test_encrypted() {
    // nothing a game sends can be read on the wire, and endpoints keyed by the OS (seed 0) connect as seeded ones do
    World w;
    auto rec = std::make_unique<Recording>(w.net.create());
    Recording* r = rec.get();
    EndpointConfig sc = server_config(), cc = client_config();
    sc.seed = 0;
    cc.seed = 0;
    Endpoint server(w.net.create(), sc);
    Endpoint client(std::move(rec), cc);
    CHECK(server.valid() && client.valid());
    w.eps = {&server, &client};
    PeerId sp;
    const PeerId cp = connect_pair(w, server, client, sp);
    CHECK(client.connected(cp) && server.connected(sp));
    std::vector<uint8_t> secret(200);
    for (size_t i = 0; i < secret.size(); ++i) secret[i] = static_cast<uint8_t>("Gadgetron"[i % 9]);
    client.send(cp, Channel::kReliable, kType, secret.data(), secret.size());
    client.send_block(cp, kType + 1, std::vector<uint8_t>(5000, 'Q').data(), 5000);
    w.step(10);
    auto ev = drain(server);
    CHECK(ev.size() == 2 && ev[0].data == secret && ev[1].data.size() == 5000);
    const std::string needle = "Gadgetron";
    for (const auto& d : r->sent) {
        const std::string s(d.begin(), d.end());
        CHECK(s.find(needle) == std::string::npos);
        CHECK(s.find(std::string(16, 'Q')) == std::string::npos);
    }
}

}  // namespace

// a connected address that starts a new session: once a second, however many it asks for; its last one comes in
void test_new_sessions() {
    World w;
    Endpoint server(w.net.create(), server_config());
    auto wire = std::make_shared<std::unique_ptr<Transport>>(w.net.create());
    struct Shared final : Transport {  // one address, several clients after one another
        std::shared_ptr<std::unique_ptr<Transport>> t;
        bool send(const Address& to, const uint8_t* d, size_t n) override { return (*t)->send(to, d, n); }
        int receive(Address& from, uint8_t* b, size_t n) override { return (*t)->receive(from, b, n); }
        Address local_address() const override { return (*t)->local_address(); }
    };
    size_t sessions = 0;
    std::unique_ptr<Endpoint> client;
    PeerId p = kNoPeer;
    const auto step = [&] {
        w.step();
        client->update(w.now);
        for (const Event& e : drain(server)) sessions += e.kind == Event::Kind::kConnected;
        drain(*client);
    };
    w.eps = {&server};
    for (uint64_t i = 0; i < 60; ++i) {  // (four frames each: about four seconds)
        auto t = std::make_unique<Shared>();
        t->t = wire;
        client = std::make_unique<Endpoint>(std::move(t), client_config(100 + i));
        p = client->connect(server.transport().local_address(), w.now);
        for (int f = 0; f < 4; ++f) step();
    }
    CHECK(sessions >= 3 && sessions <= 6);
    for (int f = 0; f < 120; ++f) step();
    CHECK(client->connected(p) && server.peers().size() == 1);
}

// an update takes so many datagrams: what is left waits for the next one
void test_many_datagrams() {
    World w;
    Endpoint server(w.net.create(), server_config());
    auto stranger = w.net.create();
    const uint8_t junk[4] = {1, 2, 3, 4};
    for (size_t i = 0; i < kMaxDatagramsAnUpdate + 100; ++i) stranger->send(server.transport().local_address(), junk, sizeof junk);
    w.eps = {&server};
    w.step();
    CHECK(server.rejected_datagrams() == kMaxDatagramsAnUpdate);
    w.step();
    CHECK(server.rejected_datagrams() == kMaxDatagramsAnUpdate + 100);
}

int main() {
    test_connect();
    test_refusals();
    for (uint64_t seed : {1ull, 2ull, 3ull}) test_bad_network(seed);
    test_unknown_messages();
    test_timeout_and_close();
    test_discovery();
    test_peer_to_peer();
    for (uint64_t seed : {1ull, 2ull}) test_garbage(seed);
    test_replayed_from_peer_address();
    test_replayed_after_the_wrap();
    test_made_up_types();
    test_host_key();
    for (uint64_t seed : {4ull, 5ull}) test_blocks(seed);
    test_encrypted();
    // (the hashes of rac1's join: 131,916 bytes; its state: megabytes)
    test_block_to_slow_receiver(6, 131'916, 100, 16'000, 0.0, 3'000'000);
    test_block_to_slow_receiver(7, 131'916, 100, 100'000, 0.0, 5'000'000);
    test_block_to_slow_receiver(8, 131'916, 60, 250'000, 0.02, 8'000'000);
    test_block_to_slow_receiver(9, 4u << 20, 100, 100'000, 0.0, 60'000'000);
    test_block_to_slow_receiver(10, 4u << 20, 100, 33'000, 0.05, 60'000'000);
    // (a sender that pumps every millisecond: rac1's guest holding its frames while it waits)
    test_block_to_slow_receiver(11, 131'916, 40, 16'000, 0.0, 5'000'000, 1'000);
    test_block_to_slow_receiver(12, 131'916, 100, 16'000, 0.0, 5'000'000, 1'000);
    test_block_to_slow_receiver(13, 4u << 20, 100, 16'000, 0.0, 60'000'000, 1'000);
    for (size_t q : {32, 24, 16})
        for (uint64_t r : {16'000ull, 17'000ull})
            test_block_to_slow_receiver(20 + q, 131'916, q, r, 0.0, 10'000'000, 20'000);
    for (size_t q : {64, 32, 24})
        for (uint64_t r : {16'000ull, 17'000ull})
            test_block_to_slow_receiver(40 + q, 131'916, q, r, 0.0, 10'000'000, 1'000);
    // (with a peer from before engine.cumulative_ack: the packet acks alone, as before)
    test_block_to_slow_receiver(90, 131'916, 100, 16'000, 0.05, 10'000'000, 16'000, true);
    test_block_to_slow_receiver(91, 2u << 20, 100, 33'000, 0.05, 60'000'000, 16'000, true);
    test_new_sessions();
    test_many_datagrams();
    return finish("net_endpoint");
}
