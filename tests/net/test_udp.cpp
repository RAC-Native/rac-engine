// UdpTransport through the OS, on this machine only: IPv4 (127.0.0.1) and, where the machine has it, IPv6 (::1) with a
// dual-stack server; a connection, messages both ways, discovery sent to the server's address.
#include <rac/net/endpoint.h>

#include <chrono>
#include <thread>

#include "check.h"

using namespace rac::net;

namespace {

uint64_t now_us() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

EndpointConfig config(bool listen) {
    EndpointConfig c;
    c.hello.game_id = 1;
    c.hello.build = "udp-test";
    c.listen = listen;
    c.info = {'l', 'a', 'n'};
    return c;
}

// run both until done() or 3 s
template <class F>
void run(Endpoint& a, Endpoint& b, F done) {
    const uint64_t until = now_us() + 3'000'000;
    while (!done() && now_us() < until) {
        a.update(now_us());
        b.update(now_us());
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

bool session(bool server_v6, const Address& loopback_of_server) {
    std::string err;
    auto st = UdpTransport::open(0, server_v6, &err);
    if (!st) {
        std::printf("  (no %s socket: %s; skipped)\n", server_v6 ? "IPv6" : "IPv4", err.c_str());
        return false;
    }
    const bool client_v6 = loopback_of_server.family == Address::Family::kIpv6;
    auto ct = UdpTransport::open(0, client_v6, &err);
    CHECK(ct != nullptr);
    if (!ct) return false;
    Address to = loopback_of_server;
    to.port = st->local_address().port;
    CHECK(to.port != 0);
    Endpoint server(std::move(st), config(true));
    Endpoint client(std::move(ct), config(false));

    client.discover(to, now_us());
    bool found = false;
    run(server, client, [&] {
        Event e;
        while (client.poll(e))
            if (e.kind == Event::Kind::kServerFound && e.data.size() == 3 && e.build == "udp-test") found = true;
        return found;
    });
    CHECK(found);

    const PeerId cp = client.connect(to, now_us());
    PeerId sp = kNoPeer;
    run(server, client, [&] {
        Event e;
        while (server.poll(e))
            if (e.kind == Event::Kind::kConnected) sp = e.peer;
        while (client.poll(e)) {
        }
        return sp != kNoPeer && client.connected(cp);
    });
    CHECK(client.connected(cp) && sp != kNoPeer);
    if (sp == kNoPeer) return false;
    for (uint32_t i = 0; i < 100; ++i) {
        client.send(cp, Channel::kReliable, kFirstGameMessageType, &i, 4);
        server.send(sp, Channel::kReliable, kFirstGameMessageType, &i, 4);
    }
    uint32_t at_server = 0, at_client = 0;
    bool order = true;
    run(server, client, [&] {
        Event e;
        while (server.poll(e))
            if (e.kind == Event::Kind::kMessage) {
                uint32_t v;
                std::memcpy(&v, e.data.data(), 4);
                order = order && v == at_server++;
            }
        while (client.poll(e))
            if (e.kind == Event::Kind::kMessage) {
                uint32_t v;
                std::memcpy(&v, e.data.data(), 4);
                order = order && v == at_client++;
            }
        return at_server == 100 && at_client == 100;
    });
    CHECK(order && at_server == 100 && at_client == 100);
    client.disconnect(cp, now_us());
    bool closed = false;
    run(server, client, [&] {
        Event e;
        while (server.poll(e))
            if (e.kind == Event::Kind::kDisconnected && e.reason == Reason::kRemoteClose) closed = true;
        while (client.poll(e)) {
        }
        return closed;
    });
    CHECK(closed);
    return true;
}

}  // namespace

int main() {
    // names and numbers to addresses (UdpTransport::resolve)
    CHECK(UdpTransport::resolve("127.0.0.1", 47110) == Address::ipv4(127, 0, 0, 1, 47110));
    CHECK(UdpTransport::resolve("127.0.0.1:5", 47110) == Address::ipv4(127, 0, 0, 1, 5));
    CHECK(UdpTransport::resolve("[::1]", 7).family == Address::Family::kIpv6);
    CHECK(UdpTransport::resolve("localhost:47111", 47110) == Address::ipv4(127, 0, 0, 1, 47111));
    // the home network: by the address alone, and by this machine's own towards it
    const auto home = [](const char* from, const char* own) {
        const Address a = Address::parse(from);
        CHECK(a.valid());
        return UdpTransport::same_home(a, Address::parse(own));
    };
    for (const char* a : {"127.0.0.1:1", "10.1.2.3:1", "172.16.0.1:1", "172.31.9.9:1", "192.168.1.7:1", "169.254.3.3:1", "[::1]:1",
                          "[fe80::1]:1", "[fd00::5]:1"})
        CHECK(home(a, "") && UdpTransport::at_home(Address::parse(a)));
    for (const char* a : {"8.8.8.8:1", "172.32.0.1:1", "192.169.1.1:1", "11.0.0.1:1", "100.63.0.1:1", "100.128.0.1:1"})
        CHECK(!home(a, a) && !UdpTransport::at_home(Address::parse(a)));
    CHECK(home("100.70.1.1:1", "100.99.2.2:1") && !home("100.70.1.1:1", "192.168.1.2:1") && !home("100.70.1.1:1", ""));
    CHECK(home("[2a01:db8:1:2::9]:1", "[2a01:db8:1:2:5::1]:1") && !home("[2a01:db8:1:3::9]:1", "[2a01:db8:1:2::1]:1"));
    CHECK(!home("[2a01:db8:1:2::9]:1", "") && !home("[2a01:db8:1:2::9]:1", "192.168.1.2:1"));
    CHECK(!home("[2001:0:1234:5678::1]:1", "[2001:0:1234:5678::2]:1"));  // (Teredo)
    CHECK(UdpTransport::same_home(Address::relay(3), {}));
    std::string err;
    CHECK(UdpTransport::resolve("localhost:99999", 47110, &err).family == Address::Family::kNone && !err.empty());
    CHECK(session(false, Address::ipv4(127, 0, 0, 1, 0)));
    // a dual-stack server reached over IPv4, then over IPv6 (where the machine has IPv6)
    if (session(true, Address::ipv4(127, 0, 0, 1, 0))) {
        Address v6 = Address::parse("[::1]:1");
        if (!session(true, v6)) std::printf("  (IPv6 loopback not usable here; skipped)\n");
    }
    return finish("net_udp");
}
