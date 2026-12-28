// UdpTransport (transport.h): POSIX sockets, or Winsock on Windows.
#include <cstdlib>
#include <cstring>
#include <string>

#include "transport.h"

#ifdef _WIN32
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
using socklen_t = int;
#else
#  include <arpa/inet.h>
#  include <netdb.h>
#  include <cerrno>
#  include <fcntl.h>
#  include <netinet/in.h>
#  include <sys/socket.h>
#  include <unistd.h>
#endif
#if defined(__WIIU__)
// (wut's sockets are IPv4 only: the IPv6 names below let the dual-stack code compile, its IPv6 paths never taken - open() refuses
// an IPv6 socket, and lobby.cpp then opens an IPv4 one)
#  include <cstdint>
#  define AF_INET6 23
#  define IPPROTO_IPV6 41
#  define IPV6_V6ONLY 27
struct in6_addr {
    uint8_t s6_addr[16];
};
struct sockaddr_in6 {
    sa_family_t sin6_family;
    in_port_t sin6_port;
    uint32_t sin6_flowinfo;
    in6_addr sin6_addr;
    uint32_t sin6_scope_id;
};
static const in6_addr in6addr_any = {};
#endif

namespace rac::net {

namespace {

#ifdef _WIN32
using Sock = SOCKET;
const Sock kNoSocket = INVALID_SOCKET;
bool winsock_up() {
    static const bool up = [] {
        WSADATA d;
        return WSAStartup(MAKEWORD(2, 2), &d) == 0;
    }();
    return up;
}
void close_socket(Sock s) { closesocket(s); }
bool set_nonblocking(Sock s) {
    u_long on = 1;
    return ioctlsocket(s, FIONBIO, &on) == 0;
}
std::string last_error() { return "winsock error " + std::to_string(WSAGetLastError()); }
#else
using Sock = int;
const Sock kNoSocket = -1;
bool winsock_up() { return true; }
void close_socket(Sock s) { close(s); }
bool set_nonblocking(Sock s) {
    const int flags = fcntl(s, F_GETFL, 0);
    return flags >= 0 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
}
std::string last_error() { return std::strerror(errno); }
#endif

Sock as_sock(intptr_t s) { return static_cast<Sock>(s); }

// an Address as a sockaddr: IPv4 as IPv4, or as v4-mapped IPv6 on a dual-stack socket
socklen_t to_sockaddr(const Address& a, bool ipv6, sockaddr_storage& ss) {
    std::memset(&ss, 0, sizeof ss);
    if (!ipv6) {
        if (a.family != Address::Family::kIpv4) return 0;
        auto* s4 = reinterpret_cast<sockaddr_in*>(&ss);
        s4->sin_family = AF_INET;
        s4->sin_port = htons(a.port);
        std::memcpy(&s4->sin_addr, a.bytes, 4);
        return sizeof(sockaddr_in);
    }
#if defined(__WIIU__)
    return 0;  // (no IPv6 socket there: see above)
#endif
    auto* s6 = reinterpret_cast<sockaddr_in6*>(&ss);
    s6->sin6_family = AF_INET6;
    s6->sin6_port = htons(a.port);
    uint8_t* b = reinterpret_cast<uint8_t*>(&s6->sin6_addr);
    if (a.family == Address::Family::kIpv4) {
        b[10] = 0xff;
        b[11] = 0xff;
        std::memcpy(b + 12, a.bytes, 4);
    } else if (a.family == Address::Family::kIpv6) {
        std::memcpy(b, a.bytes, 16);
    } else {
        return 0;
    }
    return sizeof(sockaddr_in6);
}

Address from_sockaddr(const sockaddr_storage& ss) {
    Address a;
    if (ss.ss_family == AF_INET) {
        const auto* s4 = reinterpret_cast<const sockaddr_in*>(&ss);
        a.family = Address::Family::kIpv4;
        std::memcpy(a.bytes, &s4->sin_addr, 4);
        a.port = ntohs(s4->sin_port);
#if !defined(__WIIU__)
    } else if (ss.ss_family == AF_INET6) {
        const auto* s6 = reinterpret_cast<const sockaddr_in6*>(&ss);
        const uint8_t* b = reinterpret_cast<const uint8_t*>(&s6->sin6_addr);
        static const uint8_t mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
        if (std::memcmp(b, mapped, 12) == 0) {
            a.family = Address::Family::kIpv4;
            std::memcpy(a.bytes, b + 12, 4);
        } else {
            a.family = Address::Family::kIpv6;
            std::memcpy(a.bytes, b, 16);
        }
        a.port = ntohs(s6->sin6_port);
#endif
    }
    return a;
}

}  // namespace

std::unique_ptr<UdpTransport> UdpTransport::open(uint16_t port, bool ipv6, std::string* error) { return open_at(port, ipv6, false, error); }
std::unique_ptr<UdpTransport> UdpTransport::open_local(uint16_t port, std::string* error) { return open_at(port, false, true, error); }

std::unique_ptr<UdpTransport> UdpTransport::open_at(uint16_t port, bool ipv6, bool local, std::string* error) {
    auto fail = [&](const char* what) -> std::unique_ptr<UdpTransport> {
        if (error) *error = std::string(what) + ": " + last_error();
        return nullptr;
    };
    if (!winsock_up()) return fail("WSAStartup");
#if defined(__WIIU__)
    if (ipv6) {
        if (error) *error = "socket: no IPv6 on the Wii U";
        return nullptr;
    }
#endif
    const Sock s = socket(ipv6 ? AF_INET6 : AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == kNoSocket) return fail("socket");
    std::unique_ptr<UdpTransport> t(new UdpTransport());
    t->socket_ = static_cast<intptr_t>(s);
    t->ipv6_ = ipv6;
    if (ipv6) {
        int off = 0;
        setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&off), sizeof off);
    }
    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof on);
    // (larger socket buffers, best effort: the OS caps them (Linux at net.core.rmem_max / wmem_max). The defaults hold
    // only some tens of full packets on Linux and fewer on Windows; a block's burst past that is dropped before the
    // game reads it: docs/online.md 9.19)
    int buffer = 4 << 20;
#if defined(__WIIU__)
    // (the console refuses a size past its limit instead of capping it, and keeps its small default: the largest it takes)
    for (const int which : {SO_RCVBUF, SO_SNDBUF})
        for (int size = buffer; size >= 16 << 10; size /= 2)
            if (setsockopt(s, SOL_SOCKET, which, reinterpret_cast<const char*>(&size), sizeof size) == 0) break;
#else
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&buffer), sizeof buffer);
    setsockopt(s, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&buffer), sizeof buffer);
#endif
    if (!set_nonblocking(s)) return fail("non-blocking");
    sockaddr_storage ss;
    std::memset(&ss, 0, sizeof ss);
    socklen_t len;
    if (ipv6) {
        auto* s6 = reinterpret_cast<sockaddr_in6*>(&ss);
        s6->sin6_family = AF_INET6;
        s6->sin6_addr = in6addr_any;
        s6->sin6_port = htons(port);
        len = sizeof(sockaddr_in6);
    } else {
        auto* s4 = reinterpret_cast<sockaddr_in*>(&ss);
        s4->sin_family = AF_INET;
        s4->sin_addr.s_addr = htonl(local ? INADDR_LOOPBACK : INADDR_ANY);
        s4->sin_port = htons(port);
        len = sizeof(sockaddr_in);
    }
    if (bind(s, reinterpret_cast<sockaddr*>(&ss), len) != 0) return fail("bind");
    socklen_t got = sizeof ss;
    if (getsockname(s, reinterpret_cast<sockaddr*>(&ss), &got) != 0) return fail("getsockname");
    t->local_ = from_sockaddr(ss);
    return t;
}

namespace {
bool carrier_shared(const Address& a) {  // 100.64.0.0/10: a provider's NAT, or a VPN such as Tailscale
    return a.family == Address::Family::kIpv4 && a.bytes[0] == 100 && (a.bytes[1] & 0xc0) == 64;
}
// the address this machine sends from to reach `to` (nothing is sent)
Address own_towards(const Address& to) {
    if (!winsock_up()) return {};
    const bool ipv6 = to.family == Address::Family::kIpv6;
    sockaddr_storage ss;
    const socklen_t len = to_sockaddr(to, ipv6, ss);
    if (len == 0) return {};
    const Sock s = socket(ipv6 ? AF_INET6 : AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == kNoSocket) return {};
    Address own;
    socklen_t got = sizeof ss;
    if (connect(s, reinterpret_cast<sockaddr*>(&ss), len) == 0 && getsockname(s, reinterpret_cast<sockaddr*>(&ss), &got) == 0)
        own = from_sockaddr(ss);
    close_socket(s);
    return own;
}
}  // namespace

bool UdpTransport::same_home(const Address& from, const Address& own) {
    const uint8_t* const b = from.bytes;
    if (from.family == Address::Family::kIpv4) {
        if (carrier_shared(from)) return carrier_shared(own);
        return b[0] == 127 || b[0] == 10 || (b[0] == 172 && (b[1] & 0xf0) == 16) || (b[0] == 192 && b[1] == 168) ||
               (b[0] == 169 && b[1] == 254);
    }
    if (from.family == Address::Family::kIpv6) {
        static const uint8_t self[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
        if (std::memcmp(b, self, 16) == 0 || (b[0] == 0xfe && (b[1] & 0xc0) == 0x80) || (b[0] & 0xfe) == 0xfc) return true;
        if (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0 && b[3] == 0) return false;  // (Teredo: everyone on a server shares its /64)
        return own.family == Address::Family::kIpv6 && std::memcmp(b, own.bytes, 8) == 0;
    }
    return true;  // (a relay's client, a test's network)
}

bool UdpTransport::at_home(const Address& from) {
    if (same_home(from, {})) return true;
    // (the system is asked only where its answer can change this one's)
    return (from.family == Address::Family::kIpv6 || carrier_shared(from)) && same_home(from, own_towards(from));
}

UdpTransport::~UdpTransport() {
    if (socket_ != -1) close_socket(as_sock(socket_));
}

bool UdpTransport::send(const Address& to, const uint8_t* data, size_t size) {
    sockaddr_storage ss;
    const socklen_t len = to_sockaddr(to, ipv6_, ss);
    if (len == 0) return false;
    const auto n = sendto(as_sock(socket_), reinterpret_cast<const char*>(data), static_cast<int>(size), 0,
                          reinterpret_cast<const sockaddr*>(&ss), len);
    return n >= 0 && static_cast<size_t>(n) == size;
}

int UdpTransport::receive(Address& from, uint8_t* buf, size_t capacity) {
    for (;;) {
        sockaddr_storage ss;
        socklen_t len = sizeof ss;
        const auto n = recvfrom(as_sock(socket_), reinterpret_cast<char*>(buf), static_cast<int>(capacity), 0,
                                reinterpret_cast<sockaddr*>(&ss), &len);
        if (n < 0) {
#ifdef _WIN32
            // (an ICMP "port unreachable" for an earlier send surfaces here as WSAECONNRESET: not this read's, go on)
            // (and a datagram larger than the buffer is WSAEMSGSIZE: dropped, as POSIX cuts it)
            if (WSAGetLastError() == WSAECONNRESET || WSAGetLastError() == WSAEMSGSIZE) continue;
#else
            if (errno == EINTR) continue;
#endif
            return -1;
        }
        from = from_sockaddr(ss);
        return static_cast<int>(n);
    }
}

Address UdpTransport::resolve(const std::string& text, uint16_t default_port, std::string* error) {
    // a number first ("1.2.3.4:5", "[::1]:5", with or without the port), then a name through the OS's resolver
    Address a = Address::parse(text);
    if (a.family != Address::Family::kNone) return a;
    a = Address::parse(text + ":" + std::to_string(default_port));
    if (a.family != Address::Family::kNone) return a;
    a = Address::parse("[" + text + "]:" + std::to_string(default_port));
    if (a.family != Address::Family::kNone) return a;
    std::string host = text;
    uint16_t port = default_port;
    const size_t colon = text.rfind(':');
    if (colon != std::string::npos && text.find(':') == colon) {  // (one colon: a name and a port)
        host = text.substr(0, colon);
        const std::string p = text.substr(colon + 1);
        char* end = nullptr;
        const unsigned long v = std::strtoul(p.c_str(), &end, 10);
        if (p.empty() || *end != 0 || v == 0 || v > 65535) {
            if (error) *error = "not a port: " + p;
            return {};
        }
        port = static_cast<uint16_t>(v);
    }
    if (host.empty() || !winsock_up()) {
        if (error) *error = host.empty() ? "no host" : "WSAStartup";
        return {};
    }
    addrinfo hints;
    std::memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* list = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &list) != 0 || !list) {
        if (error) *error = "cannot resolve " + host;
        return {};
    }
    Address found, v6;
    for (addrinfo* i = list; i; i = i->ai_next) {  // (IPv4 first: every socket reaches it)
        if (i->ai_family == AF_INET && found.family == Address::Family::kNone) {
            const auto* sa = reinterpret_cast<const sockaddr_in*>(i->ai_addr);
            const auto* b = reinterpret_cast<const uint8_t*>(&sa->sin_addr);
            found = Address::ipv4(b[0], b[1], b[2], b[3], port);
        } else if (i->ai_family == AF_INET6 && v6.family == Address::Family::kNone) {
            const auto* sa = reinterpret_cast<const sockaddr_in6*>(i->ai_addr);
            v6.family = Address::Family::kIpv6;
            std::memcpy(v6.bytes, &sa->sin6_addr, 16);
            v6.port = port;
        }
    }
    freeaddrinfo(list);
    if (found.family == Address::Family::kNone) found = v6;
    if (found.family == Address::Family::kNone && error) *error = "no address for " + host;
    return found;
}

}  // namespace rac::net
