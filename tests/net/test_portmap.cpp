// The port opened on the player's router (portmap.h, online.md 9.33): what a router sends, read safely; and the three
// protocols against routers of this test's own on 127.0.0.1 (UDP and TCP on free ports): one that speaks PCP, one with NAT-PMP
// only, UPnP ones that work, refuse, have the port in use, open ports only for good, sit behind another NAT, answer badly or
// not at all. Each time: what is open at the router afterwards, that it is renewed, and that it is gone when the mapper is.
#include <rac/net/portmap.h>
#include <rac/net/transport.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>

#ifdef _WIN32
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
using socklen_t = int;
#else
#  include <arpa/inet.h>
#  include <netinet/in.h>
#  include <sys/socket.h>
#  include <unistd.h>
using SOCKET = int;
#  define closesocket close
#endif

#include "check.h"

using namespace rac::net;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {

void test_urls() {
    portmap::Url u, v;
    CHECK(portmap::parse_url("http://192.168.1.1:5000/rootDesc.xml", u) && u.host == Address::ipv4(192, 168, 1, 1, 5000) && u.path == "/rootDesc.xml");
    CHECK(portmap::parse_url("HTTP://192.168.1.1", v) && v.host.port == 80 && v.path == "/");
    for (const char* bad : {"", "http://", "https://192.168.1.1/", "http://router.local/x", "http://192.168.1.1:0/", "http://192.168.1.1:99999/",
                            "http://192.168.1.1/a b", "http://192.168.1.1/a\r\nX: y", "http://192.168.1.999/", "ftp://1.2.3.4/"})
        CHECK(!portmap::parse_url(bad, v));
    CHECK(!portmap::parse_url("http://192.168.1.1/" + std::string(600, 'a'), v));
    CHECK(portmap::join_url(u, "/ctl", v) && v.host == u.host && v.path == "/ctl");
    CHECK(portmap::join_url(u, "ctl/IP", v) && v.path == "/ctl/IP");
    CHECK(portmap::join_url(u, "http://192.168.1.1:80/c", v) && v.host.port == 80);
    CHECK(!portmap::join_url(u, "http://192.168.1.2:5000/c", v));  // (another machine)
    CHECK(!portmap::join_url(u, "/c\r\nX: y", v) && !portmap::join_url(u, "", v));
}

const std::string kDescription =
    "<?xml version=\"1.0\"?>\n<root xmlns=\"urn:schemas-upnp-org:device-1-0\"><device><serviceList><service>"
    "<serviceType>urn:schemas-upnp-org:service:Layer3Forwarding:1</serviceType><controlURL>/l3</controlURL></service></serviceList>"
    "<deviceList><device><serviceList><service>\n <serviceType> urn:schemas-upnp-org:service:WANIPConnection:1 </serviceType>"
    "<serviceId>x</serviceId><controlURL>/ctl?a=1&amp;b=2</controlURL><eventSubURL/></service></serviceList></device></deviceList></device></root>";

void test_reading() {
    portmap::Url from, u;
    portmap::parse_url("http://192.168.1.1:5000/d/root.xml", from);
    const auto s = portmap::parse_description(kDescription, from);
    CHECK(s.size() == 1 && s[0].control.path == "/ctl?a=1&b=2" && s[0].control.host == from.host && std::strstr(s[0].type, "WANIPConnection:1"));
    CHECK(portmap::parse_ssdp("HTTP/1.1 200 OK\r\nST: x\r\nlocation:http://192.168.1.1:5000/d/root.xml\r\n\r\n", u) && u.path == from.path);
    CHECK(!portmap::parse_ssdp("NOTIFY * HTTP/1.1\r\nLOCATION: http://192.168.1.1/\r\n\r\n", u));
    CHECK(!portmap::parse_ssdp("HTTP/1.1 200 OK\r\n\r\n", u) && !portmap::parse_ssdp("", u));
    std::string t;
    CHECK(portmap::xml_text("<a><m:errorCode x=\"1\"> 718 </m:errorCode></a>", "errorCode", t) && t == "718");
    CHECK(!portmap::xml_text("<errorCode>" + std::string(300, '1') + "</errorCode>", "errorCode", t));
    CHECK(!portmap::xml_text("<errorCode", "errorCode", t) && !portmap::xml_text("", "errorCode", t));
    int status = 0;
    CHECK(portmap::parse_http("HTTP/1.1 500 Internal\r\nA: b\r\n\r\nbody", status, t) && status == 500 && t == "body");
    CHECK(portmap::parse_http("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3;x=y\r\nabc\r\nA\r\n0123456789\r\n0\r\n\r\n", status, t) &&
          t == "abc0123456789");
    for (const char* bad : {"", "HTTP/1.1", "HTTP/1.1 200 OK\r\n", "HTTP/1.1 2x0 OK\r\n\r\n", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nffffff\r\nabc",
                            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nfffffffffffffffff\r\n", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n\r\n"})
        CHECK(!portmap::parse_http(bad, status, t));
    // cut and damaged everywhere: nothing read past the end (the sanitizers' work), nothing found that is not this host's
    uint32_t r = 1;
    const auto next = [&r] { return r = r * 1664525u + 1013904223u, r >> 8; };
    const std::string answers[] = {kDescription, "HTTP/1.1 200 OK\r\nLocation: http://192.168.1.1:5000/d/root.xml\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nabcde\r\n0\r\n\r\n"};
    for (const std::string& whole : answers)
        for (int i = 0; i < 20'000; ++i) {
            std::string x = whole.substr(0, next() % (whole.size() + 1));
            for (int n = static_cast<int>(next() % 4); n > 0 && !x.empty(); --n) x[next() % x.size()] = static_cast<char>(next());
            for (const portmap::Service& f : portmap::parse_description(x, from)) CHECK(std::memcmp(f.control.host.bytes, from.host.bytes, 4) == 0);
            portmap::parse_ssdp(x, u);
            portmap::parse_http(x, status, t);
        }
}

void test_addresses() {
    CHECK(Address::ipv4(8, 8, 8, 8, 1).is_public() && Address::ipv4(100, 128, 0, 1, 1).is_public() && Address::ipv4(172, 32, 0, 1, 1).is_public());
    for (const Address& a : {Address::ipv4(10, 0, 0, 1, 1), Address::ipv4(172, 16, 0, 1, 1), Address::ipv4(192, 168, 1, 1, 1), Address::ipv4(169, 254, 0, 1, 1)})
        CHECK(a.is_private() && !a.is_public());
    for (const Address& a : {Address::ipv4(127, 0, 0, 1, 1), Address::ipv4(0, 0, 0, 0, 1), Address::ipv4(100, 64, 0, 1, 1), Address::ipv4(100, 127, 0, 1, 1),
                             Address::ipv4(239, 255, 255, 250, 1), Address::ipv4(255, 255, 255, 255, 1), Address::ipv4(203, 0, 113, 9, 1), Address::loopback(1), Address{}})
        CHECK(!a.is_public() && !a.is_private());
}

// a home router with whichever protocols, on 127.0.0.1
struct Router {
    enum class Pmp { kNone, kPcp, kNatPmp, kPcpLong };
    enum class Upnp { kNone, kGood, kRefuses, kPermanentOnly, kGarbage, kSilent, kElsewhere, kIgnoresTime };
    Pmp pmp;
    Upnp upnp;
    std::string outside = "8.8.4.4";
    std::map<uint32_t, std::string> open;  // external port -> "client:port"
    std::map<uint32_t, uint32_t> lease;
    std::map<uint32_t, std::string> name;
    int opened = 0;                         // requests that opened or renewed
    mutable std::mutex mutex;
    std::unique_ptr<UdpTransport> pmp_socket, ssdp_socket;
    SOCKET http = static_cast<SOCKET>(-1);
    uint16_t http_port = 0;
    std::atomic<bool> stop{false};
    std::thread thread;

    Router(Pmp p, Upnp u) : pmp(p), upnp(u) {
        pmp_socket = UdpTransport::open_local(0);
        ssdp_socket = UdpTransport::open_local(0);
        CHECK(pmp_socket && ssdp_socket);
        http = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a;
        std::memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        CHECK(bind(http, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0 && listen(http, 8) == 0);
        socklen_t len = sizeof a;
        getsockname(http, reinterpret_cast<sockaddr*>(&a), &len);
        http_port = ntohs(a.sin_port);
        thread = std::thread([this] { run(); });
    }
    ~Router() {
        stop = true;
        thread.join();
        closesocket(http);
    }
    PortMapConfig config(uint32_t lease_s = 600) const {
        PortMapConfig c;
        c.port = 47100;
        c.lease_s = lease_s;
        c.gateway = Address::ipv4(127, 0, 0, 1, pmp_socket->local_address().port);
        c.ssdp = Address::ipv4(127, 0, 0, 1, ssdp_socket->local_address().port);
        return c;
    }
    size_t count() const {
        const std::lock_guard lock(mutex);
        return open.size();
    }
    std::string at(uint32_t port) const {
        const std::lock_guard lock(mutex);
        const auto i = open.find(port);
        return i == open.end() ? "" : i->second;
    }
    int opens() const {
        const std::lock_guard lock(mutex);
        return opened;
    }

    void set(uint32_t external, const std::string& client, uint32_t seconds) {
        if (seconds == 0) {
            open.erase(external);
            return;
        }
        open[external] = client;
        lease[external] = seconds;
        ++opened;
    }
    void pmp_answer() {
        uint8_t q[1500];
        Address from;
        const int n = pmp_socket->receive(from, q, sizeof q);
        if (n < 2 || pmp == Pmp::kNone) return;
        const std::lock_guard lock(mutex);
        const Address out = Address::parse(outside + ":1");
        std::vector<uint8_t> a;
        if (q[0] == 2 && pmp == Pmp::kNatPmp) {
            a = {0, 0x81, 0, 1, 0, 0, 0, 9};
        } else if (q[0] == 2 && n == 60 && q[1] == 1) {
            a.assign(q, q + 60);
            a[1] = 0x81;
            a[3] = 0;
            std::memset(&a[44], 0, 10);
            a[54] = a[55] = 0xff;
            std::memcpy(&a[56], out.bytes, 4);
            if (pmp == Pmp::kPcpLong && (q[6] || q[7])) a[5] = 1;  // (a day and more)
            set(static_cast<uint32_t>(q[42] << 8 | q[43]), "127.0.0.1:47100", static_cast<uint32_t>(q[6] << 8 | q[7]));
        } else if (q[0] == 0 && q[1] == 0) {
            a = {0, 128, 0, 0, 0, 0, 0, 9, out.bytes[0], out.bytes[1], out.bytes[2], out.bytes[3]};
        } else if (q[0] == 0 && q[1] == 1 && n == 12) {
            const uint32_t seconds = static_cast<uint32_t>(q[10] << 8 | q[11]);
            const uint32_t want = seconds ? 50'000u : 0u;  // (the router chooses another port than asked for)
            a = {0, 129, 0, 0, 0, 0, 0, 9, q[4], q[5], static_cast<uint8_t>(want >> 8), static_cast<uint8_t>(want), 0, 0, q[10], q[11]};
            set(50'000, "127.0.0.1:47100", seconds);
        }
        if (!a.empty()) pmp_socket->send(from, a.data(), a.size());
    }
    void ssdp_answer() {
        uint8_t q[1500];
        Address from;
        const int n = ssdp_socket->receive(from, q, sizeof q);
        if (n <= 0 || upnp == Upnp::kNone) return;
        const std::string host = upnp == Upnp::kElsewhere ? "192.168.77.1" : "127.0.0.1";
        const std::string a = "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=120\r\nLOCATION: http://" + host + ":" + std::to_string(http_port) + "/root.xml\r\n\r\n";
        ssdp_socket->send(from, reinterpret_cast<const uint8_t*>(a.data()), a.size());
    }
    static std::string value(const std::string& xml, const char* name) {
        std::string v;
        return portmap::xml_text(xml, name, v) ? v : "";
    }
    static std::string error(int code) {
        return "HTTP/1.1 500 Internal Server Error\r\nConnection: close\r\n\r\n<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>" +
               std::to_string(code) + "</errorCode></UPnPError></detail></s:Fault></s:Body></s:Envelope>";
    }
    std::string http_answer(const std::string& q) {
        const std::lock_guard lock(mutex);
        if (upnp == Upnp::kGarbage) return std::string(5'000, '<') + std::string("\0\xff>", 3);
        if (q.compare(0, 14, "GET /root.xml ") == 0) return "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(kDescription.size()) + "\r\n\r\n" + kDescription;
        if (q.compare(0, 18, "POST /ctl?a=1&b=2 ") != 0) return "HTTP/1.1 404 Not Found\r\n\r\n";
        const auto is = [&](const char* action) { return q.find(std::string("#") + action + "\"") != std::string::npos; };
        const std::string body = q.substr(q.find("\r\n\r\n") + 4), ok = "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n";
        const uint32_t port = static_cast<uint32_t>(std::atoi(value(body, "NewExternalPort").c_str()));
        if (is("GetExternalIPAddress")) return ok + "<u:R><NewExternalIPAddress>" + outside + "</NewExternalIPAddress></u:R>";
        if (is("GetSpecificPortMappingEntry")) {
            const auto i = open.find(port);
            if (i == open.end()) return error(714);
            const size_t colon = i->second.find(':');
            return ok + "<NewInternalPort>" + i->second.substr(colon + 1) + "</NewInternalPort><NewInternalClient>" + i->second.substr(0, colon) +
                   "</NewInternalClient><NewPortMappingDescription>" + name[port] + "</NewPortMappingDescription><NewLeaseDuration>" +
                   std::to_string(lease[port]) + "</NewLeaseDuration>";
        }
        if (is("DeletePortMapping")) {
            open.erase(port);
            return ok;
        }
        if (is("AddPortMapping")) {
            const int seconds = std::atoi(value(body, "NewLeaseDuration").c_str());
            if (upnp == Upnp::kRefuses) return error(606);
            if (upnp == Upnp::kPermanentOnly && seconds != 0) return error(725);
            if (value(body, "NewProtocol") != "UDP") return error(402);
            set(port, value(body, "NewInternalClient") + ":" + value(body, "NewInternalPort"), static_cast<uint32_t>(seconds));
            name[port] = value(body, "NewPortMappingDescription");
            if (upnp == Upnp::kIgnoresTime) lease[port] = 0;
            return ok;
        }
        return error(401);
    }
    void run() {
        while (!stop) {
            pmp_answer();
            ssdp_answer();
            fd_set set;
            FD_ZERO(&set);
            FD_SET(http, &set);
            timeval tv{0, 5'000};
            if (select(static_cast<int>(http) + 1, &set, nullptr, nullptr, &tv) <= 0) continue;
            const SOCKET c = accept(http, nullptr, nullptr);
            if (upnp == Upnp::kSilent) {
                silent.push_back(c);
                continue;
            }
            std::string q;
            char buf[4096];
            for (;;) {
                const auto n = recv(c, buf, sizeof buf, 0);
                if (n <= 0) break;
                q.append(buf, static_cast<size_t>(n));
                const size_t head = q.find("\r\n\r\n"), length = q.find("Content-Length: ");
                if (head != std::string::npos && (length == std::string::npos || q.size() - head - 4 >= std::strtoul(q.c_str() + length + 16, nullptr, 10))) break;
            }
            const std::string a = http_answer(q);
            send(c, a.data(), static_cast<int>(a.size()), 0);
            closesocket(c);
        }
        for (SOCKET c : silent) closesocket(c);
    }
    std::vector<SOCKET> silent;
};

PortMapResult settle(const PortMapper& m, std::chrono::milliseconds t = 12'000ms) {
    const auto end = Clock::now() + t;
    while (m.result().state == PortMapResult::State::kSearching && Clock::now() < end) std::this_thread::sleep_for(10ms);
    return m.result();
}
template <typename F>
bool soon(F f, std::chrono::milliseconds t = 4'000ms) {
    const auto end = Clock::now() + t;
    while (!f() && Clock::now() < end) std::this_thread::sleep_for(10ms);
    return f();
}
// destroying never waits for the router
void drop(std::unique_ptr<PortMapper>& m) {
    const auto at = Clock::now();
    m.reset();
    CHECK(Clock::now() - at < 50ms);
}

void test_opens(Router::Pmp p, Router::Upnp u, const char* how, uint16_t external) {
    Router r(p, u);
    auto m = open_port_mapper(r.config(2));  // (two seconds: renewed after one)
    const PortMapResult got = settle(*m);
    CHECK(got.state == PortMapResult::State::kOpen && got.detail == how);
    CHECK(got.external == Address::ipv4(8, 8, 4, 4, external));
    CHECK(r.count() == 1 && r.at(external) == "127.0.0.1:47100");
    const int before = r.opens();
    CHECK(soon([&] { return r.opens() > before; }));
    CHECK(m->result().state == PortMapResult::State::kOpen && r.count() == 1);
    drop(m);
    CHECK(soon([&] { return r.count() == 0; }));
}

void test_none(Router::Pmp p, Router::Upnp u, const char* why, const char* outside = nullptr) {
    Router r(p, u);
    if (outside) {
        const std::lock_guard lock(r.mutex);
        r.outside = outside;
    }
    auto m = open_port_mapper(r.config());
    const PortMapResult got = settle(*m);
    if (got.state != PortMapResult::State::kNone || got.detail.find(why) == std::string::npos) std::fprintf(stderr, "expected \"%s\", got \"%s\"\n", why, got.detail.c_str());
    CHECK(got.state == PortMapResult::State::kNone && got.detail.find(why) != std::string::npos);
    CHECK(soon([&] { return r.count() == 0; }));
    drop(m);
}

// a port that is open already stays as it is, and another is asked for: another machine's; this one's, put there for good by the
// player, or for a time by another program, or for another port
void test_in_use(const std::string& client, uint32_t seconds, const std::string& name) {
    Router r(Router::Pmp::kNone, Router::Upnp::kGood);
    {
        const std::lock_guard lock(r.mutex);
        r.open[47100] = client;
        r.lease[47100] = seconds;
        r.name[47100] = name;
    }
    auto m = open_port_mapper(r.config());
    const PortMapResult got = settle(*m);
    CHECK(got.state == PortMapResult::State::kOpen && got.external.port >= 49152);
    CHECK(r.at(47100) == client && r.at(got.external.port) == "127.0.0.1:47100");
    drop(m);
    CHECK(soon([&] { return r.count() == 1; }) && r.at(47100) == client);
}

// what a game that crashed left open is taken over, and then removed
void test_left_over() {
    Router r(Router::Pmp::kNone, Router::Upnp::kGood);
    {
        const std::lock_guard lock(r.mutex);
        r.open[47100] = "127.0.0.1:47100";
        r.lease[47100] = 300;
        r.name[47100] = "RAC Native";
    }
    auto m = open_port_mapper(r.config());
    CHECK(settle(*m).external.port == 47100);
    drop(m);
    CHECK(soon([&] { return r.count() == 0; }));
}

// a game left and hosted again at once, on the same port: the first one's removal does not take the second's
void test_again() {
    Router r(Router::Pmp::kNone, Router::Upnp::kGood);
    auto a = open_port_mapper(r.config());
    CHECK(settle(*a).state == PortMapResult::State::kOpen);
    drop(a);
    auto b = open_port_mapper(r.config());
    CHECK(settle(*b).state == PortMapResult::State::kOpen);
    std::this_thread::sleep_for(300ms);
    CHECK(r.at(47100) == "127.0.0.1:47100");
    drop(b);
    CHECK(soon([&] { return r.count() == 0; }));
}

// dropped at any moment of the search: nothing stays open
void test_dropped() {
    Router r(Router::Pmp::kNone, Router::Upnp::kGood);
    for (int ms : {0, 200, 1'000, 1'260, 1'300, 1'550, 1'600}) {
        auto m = open_port_mapper(r.config());
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        drop(m);
        std::this_thread::sleep_for(500ms);
        CHECK(r.count() == 0);
    }
}

}  // namespace

int main() {
    using P = Router::Pmp;
    using U = Router::Upnp;
    test_urls();
    test_reading();
    test_addresses();
    test_opens(P::kPcp, U::kNone, "PCP", 47100);
    test_opens(P::kNatPmp, U::kNone, "NAT-PMP", 50000);
    test_opens(P::kNone, U::kGood, "UPnP", 47100);
    test_none(P::kNone, U::kNone, "no router answered");
    test_none(P::kNone, U::kRefuses, "refused (606)");
    test_none(P::kNone, U::kPermanentOnly, "only opens ports for good");
    test_none(P::kNone, U::kGarbage, "UPnP: ");
    test_none(P::kNone, U::kSilent, "no answer");
    test_none(P::kNone, U::kElsewhere, "no router answered");
    test_none(P::kPcp, U::kNone, "behind another NAT", "100.64.3.3");
    test_none(P::kNatPmp, U::kNone, "behind another NAT", "10.1.1.1");
    test_none(P::kNone, U::kGood, "behind another NAT", "192.168.0.2");
    test_none(P::kNone, U::kGood, "not connected", "0.0.0.0");
    test_none(P::kNone, U::kIgnoresTime, "only opens ports for good");
    test_none(P::kPcpLong, U::kNone, "longer than asked");
    test_in_use("192.168.1.9:47100", 600, "RAC Native");
    test_in_use("127.0.0.1:47100", 0, "my server");
    test_in_use("127.0.0.1:47100", 600, "another program");
    test_in_use("127.0.0.1:5000", 600, "RAC Native");
    test_left_over();
    test_again();
    test_dropped();
    return finish("net_portmap");
}
