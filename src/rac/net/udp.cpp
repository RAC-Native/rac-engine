// UdpTransport (transport.h): POSIX sockets, or Winsock on Windows.
#include <cstring>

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
#  include <cerrno>
#  include <fcntl.h>
#  include <netinet/in.h>
#  include <sys/socket.h>
#  include <unistd.h>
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
    }
    return a;
}

}  // namespace

std::unique_ptr<UdpTransport> UdpTransport::open(uint16_t port, bool ipv6, std::string* error) {
    auto fail = [&](const char* what) -> std::unique_ptr<UdpTransport> {
        if (error) *error = std::string(what) + ": " + last_error();
        return nullptr;
    };
    if (!winsock_up()) return fail("WSAStartup");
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
        s4->sin_addr.s_addr = htonl(INADDR_ANY);
        s4->sin_port = htons(port);
        len = sizeof(sockaddr_in);
    }
    if (bind(s, reinterpret_cast<sockaddr*>(&ss), len) != 0) return fail("bind");
    socklen_t got = sizeof ss;
    if (getsockname(s, reinterpret_cast<sockaddr*>(&ss), &got) != 0) return fail("getsockname");
    t->local_ = from_sockaddr(ss);
    return t;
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

}  // namespace rac::net
