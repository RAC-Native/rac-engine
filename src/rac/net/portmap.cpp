// rac::net's port mapping (portmap.h): PCP, NAT-PMP and UPnP IGD.
#include "portmap.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <utility>

#if !defined(__WIIU__)
#  include <atomic>
#  include <chrono>
#  include <condition_variable>
#  include <functional>
#  include <mutex>
#  include <thread>

#  include "crypto.h"
#  ifdef _WIN32
#    ifndef NOMINMAX
#      define NOMINMAX
#    endif
#    include <winsock2.h>
#    include <ws2tcpip.h>
#    include <iphlpapi.h>
using socklen_t = int;
#  else
#    include <arpa/inet.h>
#    include <cerrno>
#    include <cstdio>
#    include <fcntl.h>
#    include <netinet/in.h>
#    include <poll.h>
#    include <sys/socket.h>
#    include <unistd.h>
#    if defined(__APPLE__)
#      include <net/route.h>
#      include <sys/sysctl.h>
#    endif
#  endif
#endif

namespace rac::net {

namespace portmap {

namespace {

constexpr size_t kMaxUrl = 512, kMaxText = 256, kMaxServices = 8;

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }
bool same_word(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return lower(x) == lower(y); });
}
std::string_view trim(std::string_view s) {
    const char* const blank = " \t\r\n";
    const size_t a = s.find_first_not_of(blank);
    return a == std::string_view::npos ? std::string_view() : s.substr(a, s.find_last_not_of(blank) - a + 1);
}

// "Name: value" of a header block, the first of that name
bool header(std::string_view head, std::string_view name, std::string_view& value) {
    for (size_t at = 0; at < head.size();) {
        const size_t end = std::min(head.find('\n', at), head.size());
        const std::string_view line = head.substr(at, end - at);
        const size_t colon = line.find(':');
        if (colon != std::string_view::npos && same_word(trim(line.substr(0, colon)), name)) {
            value = trim(line.substr(colon + 1));
            return true;
        }
        at = end + 1;
    }
    return false;
}

// the next tag from `at` on: its name without prefix ("/service" for a closing one) and what follows it up to the next tag
bool next_tag(std::string_view xml, size_t& at, std::string& name, std::string_view& text) {
    const size_t open = xml.find('<', at);
    if (open == std::string_view::npos) return false;
    const size_t close = xml.find('>', open);
    if (close == std::string_view::npos) return false;
    std::string_view tag = xml.substr(open + 1, close - open - 1);
    const bool closing = !tag.empty() && tag[0] == '/';
    if (closing) tag.remove_prefix(1);
    tag = tag.substr(0, tag.find_first_of(" \t\r\n/"));
    if (const size_t colon = tag.rfind(':'); colon != std::string_view::npos) tag.remove_prefix(colon + 1);
    name.assign(closing ? "/" : "");
    name.append(tag.substr(0, kMaxText));
    at = close + 1;
    text = trim(xml.substr(at, std::min(xml.find('<', at), xml.size()) - at));
    return true;
}

bool decode(std::string_view text, size_t max, std::string& out) {
    static constexpr std::pair<std::string_view, char> kEntities[] = {
        {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}};
    out.clear();
    if (text.size() > max) return false;
    while (!text.empty()) {
        char c = text[0];
        size_t used = 1;
        if (c == '&')
            for (const auto& [entity, is] : kEntities)
                if (text.substr(0, entity.size()) == entity) c = is, used = entity.size();
        out.push_back(c);
        text.remove_prefix(used);
    }
    return true;
}

}  // namespace

bool parse_url(std::string_view text, Url& out) {
    constexpr std::string_view kScheme = "http://";
    if (text.size() > kMaxUrl || text.size() <= kScheme.size() || !same_word(text.substr(0, kScheme.size()), kScheme)) return false;
    if (std::any_of(text.begin(), text.end(), [](char c) { return c <= ' ' || c > '~'; })) return false;
    text.remove_prefix(kScheme.size());
    const size_t slash = std::min(text.find('/'), text.size());
    std::string host(text.substr(0, slash));
    if (host.find(':') == std::string::npos) host += ":80";
    Url u;
    u.host = Address::parse(host);
    if (u.host.family != Address::Family::kIpv4 || u.host.port == 0) return false;
    u.path = slash < text.size() ? std::string(text.substr(slash)) : "/";
    out = std::move(u);
    return true;
}

bool join_url(const Url& base, std::string_view text, Url& out) {
    if (text.empty() || text.size() > kMaxUrl) return false;
    Url u;
    if (text.find("://") != std::string_view::npos) {
        if (!parse_url(text, u) || std::memcmp(u.host.bytes, base.host.bytes, 4) != 0) return false;
    } else {
        if (std::any_of(text.begin(), text.end(), [](char c) { return c <= ' ' || c > '~'; })) return false;
        u.host = base.host;
        u.path = text[0] == '/' ? std::string(text) : base.path.substr(0, base.path.rfind('/') + 1) + std::string(text);
    }
    out = std::move(u);
    return true;
}

bool parse_ssdp(std::string_view d, Url& location) {
    std::string_view value;
    return d.substr(0, 5) == "HTTP/" && d.substr(0, d.find('\n')).find(" 200") != std::string_view::npos &&
           header(d, "location", value) && parse_url(value, location);
}

std::vector<Service> parse_description(std::string_view xml, const Url& from) {
    static constexpr const char* kTypes[] = {"urn:schemas-upnp-org:service:WANIPConnection:2",
                                             "urn:schemas-upnp-org:service:WANIPConnection:1",
                                             "urn:schemas-upnp-org:service:WANPPPConnection:1"};
    std::vector<Service> found;
    Url base = from;
    std::string name, value, control;
    std::string_view text;
    const char* type = nullptr;
    for (size_t at = 0; found.size() < kMaxServices && next_tag(xml, at, name, text);) {
        if (name == "URLBase") {
            Url u;
            if (decode(text, kMaxUrl, value) && !value.empty() && join_url(from, value, u)) base = std::move(u);
        } else if (name == "service") {
            type = nullptr;
            control.clear();
        } else if (name == "serviceType") {
            type = nullptr;
            for (const char* t : kTypes)
                if (text == t) type = t;
        } else if (name == "controlURL") {
            if (!decode(text, kMaxUrl, control)) control.clear();
        } else if (name == "/service") {
            Service s{type, {}};
            if (type != nullptr && join_url(base, control, s.control)) found.push_back(std::move(s));
            type = nullptr;
        }
    }
    return found;
}

bool xml_text(std::string_view xml, std::string_view name, std::string& out) {
    std::string tag;
    std::string_view text;
    for (size_t at = 0; next_tag(xml, at, tag, text);)
        if (tag == name) return decode(text, kMaxText, out);
    return false;
}

bool parse_http(std::string_view r, int& status, std::string& body) {
    if (r.substr(0, 5) != "HTTP/") return false;
    size_t head_end = r.find("\r\n\r\n"), skip = 4;
    if (head_end == std::string_view::npos) head_end = r.find("\n\n"), skip = 2;
    if (head_end == std::string_view::npos) return false;
    const std::string_view head = r.substr(0, head_end + 1);
    const size_t space = head.find(' ');
    if (space == std::string_view::npos || space + 4 > head.size()) return false;
    status = 0;
    for (size_t i = space + 1; i < space + 4; ++i) {
        if (head[i] < '0' || head[i] > '9') return false;
        status = status * 10 + (head[i] - '0');
    }
    std::string_view rest = r.substr(head_end + skip), value;
    body.clear();
    if (!header(head, "transfer-encoding", value) || !same_word(value, "chunked")) {
        body.assign(rest);
        return true;
    }
    for (;;) {
        const size_t line = rest.find('\n');
        if (line == std::string_view::npos) return false;
        size_t size = 0, digits = 0;
        for (const char c : rest.substr(0, line)) {
            const char l = lower(c);
            const int v = l >= '0' && l <= '9' ? l - '0' : l >= 'a' && l <= 'f' ? l - 'a' + 10 : -1;
            if (v < 0) break;
            if (++digits > 6) return false;
            size = size * 16 + static_cast<size_t>(v);
        }
        if (digits == 0) return false;
        rest.remove_prefix(line + 1);
        if (size == 0) return true;
        if (size > rest.size()) return false;
        body.append(rest.substr(0, size));
        rest.remove_prefix(size);
        if (rest.substr(0, 1) == "\r") rest.remove_prefix(1);
        if (rest.substr(0, 1) == "\n") rest.remove_prefix(1);
    }
}

}  // namespace portmap

#if defined(__WIIU__)

std::unique_ptr<PortMapper> open_port_mapper(const PortMapConfig&) { return nullptr; }

#else

namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using portmap::Url;

constexpr size_t kMaxResponse = 256 << 10;
constexpr uint32_t kMinLease = 30;
const milliseconds kSlice(50);

// --- sockets (IPv4 only: a router's own side) ---

#ifdef _WIN32
using Sock = SOCKET;
const Sock kNoSocket = INVALID_SOCKET;
bool sockets_up() {
    static const bool up = [] {
        WSADATA d;
        return WSAStartup(MAKEWORD(2, 2), &d) == 0;
    }();
    return up;
}
void close_sock(Sock s) { closesocket(s); }
bool nonblocking(Sock s) {
    u_long on = 1;
    return ioctlsocket(s, FIONBIO, &on) == 0;
}
bool would_block() {
    const int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
}
// (select: WSAPoll does not report a refused connection on older Windows)
bool ready(Sock s, bool write, milliseconds t) {
    fd_set set, bad;
    FD_ZERO(&set);
    FD_ZERO(&bad);
    FD_SET(s, &set);
    FD_SET(s, &bad);
    timeval tv{0, static_cast<long>(t.count() * 1000)};
    return select(0, write ? nullptr : &set, write ? &set : nullptr, &bad, &tv) > 0;
}
#else
using Sock = int;
const Sock kNoSocket = -1;
bool sockets_up() { return true; }
void close_sock(Sock s) { close(s); }
bool nonblocking(Sock s) {
    const int flags = fcntl(s, F_GETFL, 0);
    return flags >= 0 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0 && fcntl(s, F_SETFD, FD_CLOEXEC) == 0;
}
bool would_block() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EINTR; }
bool ready(Sock s, bool write, milliseconds t) {
    pollfd p{s, static_cast<short>(write ? POLLOUT : POLLIN), 0};
    return poll(&p, 1, static_cast<int>(t.count())) > 0;
}
#endif

sockaddr_in to_sockaddr(const Address& a) {
    sockaddr_in s;
    std::memset(&s, 0, sizeof s);
    s.sin_family = AF_INET;
    s.sin_port = htons(a.port);
    std::memcpy(&s.sin_addr, a.bytes, 4);
    return s;
}
Address from_sockaddr(const sockaddr_in& s) {
    uint8_t b[4];
    std::memcpy(b, &s.sin_addr, 4);
    return Address::ipv4(b[0], b[1], b[2], b[3], ntohs(s.sin_port));
}
bool same_host(const Address& a, const Address& b) { return a.family == b.family && std::memcmp(a.bytes, b.bytes, 16) == 0; }

struct Socket {
    Sock s = kNoSocket;
    explicit Socket(int type) {
        if (sockets_up()) s = socket(AF_INET, type, 0);
        if (s != kNoSocket && !nonblocking(s)) {
            close_sock(s);
            s = kNoSocket;
        }
#if defined(SO_NOSIGPIPE)
        int on = 1;
        if (s != kNoSocket) setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
    }
    ~Socket() {
        if (s != kNoSocket) close_sock(s);
    }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    explicit operator bool() const { return s != kNoSocket; }
    int connect_to(const Address& a) {
        const sockaddr_in to = to_sockaddr(a);
        return connect(s, reinterpret_cast<const sockaddr*>(&to), sizeof to);
    }
    Address local() const {
        sockaddr_in a;
        std::memset(&a, 0, sizeof a);
        socklen_t len = sizeof a;
        return getsockname(s, reinterpret_cast<sockaddr*>(&a), &len) == 0 ? from_sockaddr(a) : Address{};
    }
};

// this machine's address on the way to a router (a connected UDP socket: nothing is sent)
Address local_towards(const Address& router) {
    Socket s(SOCK_DGRAM);
    return s && s.connect_to(router) == 0 ? s.local() : Address{};
}

Address default_gateway() {
#if defined(_WIN32)
    MIB_IPFORWARDROW row;
    std::memset(&row, 0, sizeof row);
    if (GetBestRoute(htonl(0x08080808), 0, &row) != NO_ERROR || row.dwForwardNextHop == 0) return {};
    in_addr next;
    std::memcpy(&next, &row.dwForwardNextHop, 4);
    sockaddr_in s;
    std::memset(&s, 0, sizeof s);
    s.sin_addr = next;
    return from_sockaddr(s);
#elif defined(__APPLE__)
    int mib[6] = {CTL_NET, PF_ROUTE, 0, AF_INET, NET_RT_FLAGS, RTF_GATEWAY};
    size_t size = 0;
    if (sysctl(mib, 6, nullptr, &size, nullptr, 0) != 0 || size == 0) return {};
    std::vector<char> buf(size);
    if (sysctl(mib, 6, buf.data(), &size, nullptr, 0) != 0) return {};
    for (size_t at = 0; at + sizeof(rt_msghdr) <= size;) {
        rt_msghdr rt;
        std::memcpy(&rt, buf.data() + at, sizeof rt);
        if (rt.rtm_msglen < sizeof rt || at + rt.rtm_msglen > size) break;
        sockaddr_in dst, gateway;
        std::memset(&dst, 0xff, sizeof dst);
        std::memset(&gateway, 0, sizeof gateway);
        size_t a = at + sizeof rt;
        for (int i = 0; i < RTAX_MAX && a < at + rt.rtm_msglen; ++i) {
            if (!(rt.rtm_addrs & (1 << i))) continue;
            const size_t len = static_cast<uint8_t>(buf[a]);  // (sa_len)
            sockaddr_in* const into = i == RTAX_DST ? &dst : i == RTAX_GATEWAY ? &gateway : nullptr;
            if (into != nullptr) {
                std::memset(into, 0, sizeof *into);
                std::memcpy(into, buf.data() + a, std::min({len, sizeof *into, at + rt.rtm_msglen - a}));
            }
            a += len ? (len + 3) & ~size_t{3} : 4;
        }
        if (dst.sin_addr.s_addr == 0 && gateway.sin_family == AF_INET && gateway.sin_addr.s_addr != 0) {
            gateway.sin_port = 0;
            return from_sockaddr(gateway);
        }
        at += rt.rtm_msglen;
    }
    return {};
#else
    // (Linux; Android keeps the file from apps: no gateway then, and no port)
    std::FILE* f = std::fopen("/proc/net/route", "r");
    if (f == nullptr) return {};
    char line[256];
    Address best;
    unsigned long best_metric = ~0UL;
    while (std::fgets(line, sizeof line, f)) {
        unsigned dest, gateway, flags;
        unsigned long metric;
        if (std::sscanf(line, "%*63s %x %x %x %*u %*u %lu", &dest, &gateway, &flags, &metric) != 4) continue;
        if (dest != 0 || !(flags & 2) || gateway == 0 || metric >= best_metric) continue;  // (2: RTF_GATEWAY)
        best_metric = metric;
        sockaddr_in s;
        std::memset(&s, 0, sizeof s);
        std::memcpy(&s.sin_addr, &gateway, 4);
        best = from_sockaddr(s);
    }
    std::fclose(f);
    return best;
#endif
}

void put16(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v >> 8);
    p[1] = static_cast<uint8_t>(v);
}
void put32(uint8_t* p, uint32_t v) {
    put16(p, v >> 16);
    put16(p + 2, v);
}
uint32_t get16(const uint8_t* p) { return static_cast<uint32_t>(p[0] << 8 | p[1]); }
uint32_t get32(const uint8_t* p) { return get16(p) << 16 | get16(p + 2); }

// the mappers of this process. One that closes removes its mapping first: the next waits for it (the same port, opened again
// at once, would lose its new mapping to the old one's removal), and so does the process's exit, a second at most.
struct Closing {
    std::mutex mutex;
    std::condition_variable changed;
    int count = 0;

    void wait(milliseconds t, const std::atomic<bool>* give_up = nullptr) {
        std::unique_lock lock(mutex);
        changed.wait_for(lock, t, [&] { return count == 0 || (give_up != nullptr && *give_up); });
    }
    static Closing& all() {
        static Closing* const c = new Closing;  // (never destroyed: a thread may outlive the statics)
        return *c;
    }
};

class Mapping {
public:
    explicit Mapping(PortMapConfig c) : config_(std::move(c)) {}

    void work() {
        Closing::all().wait(milliseconds(3'000), &closing_);
        if (closing_) return;
        search();
        while (!closing_ && open_) {
            // renewed at half its time; a router that lost it (restarted), or left: all over again
            if (!hold(milliseconds(1'000) * std::max(lease_ / 2, 1u))) break;
            const Address before = external_;
            open_ = false;
            if (!renew_()) search();
            else if (external_ != before || result().state != PortMapResult::State::kOpen) say(PortMapResult::State::kOpen);
        }
        if (remove_) remove_();
    }

    PortMapResult result() const {
        const std::lock_guard lock(mutex_);
        return result_;
    }
    void close() {
        {
            const std::lock_guard lock(mutex_);
            closing_ = true;
        }
        wake_.notify_all();
    }

private:
    using Deadline = Clock::time_point;
    static Deadline in(int ms) { return Clock::now() + milliseconds(ms); }

    bool sleep(milliseconds t) {
        std::unique_lock lock(mutex_);
        return !wake_.wait_for(lock, t, [this] { return closing_.load(); });
    }
    static constexpr milliseconds kLookEvery{2'000};
    // the time until the renewal. A VPN turned on meanwhile hides this home's address: the port is not told to anyone from then
    // on, until the way out is the router's again. false: closed
    bool hold(milliseconds t) {
        const Deadline end = Clock::now() + t;
        const bool look = !config_.gateway.valid() && !config_.ssdp.valid();
        bool told = true;
        for (auto left = t; left.count() > 0; left = std::chrono::duration_cast<milliseconds>(end - Clock::now())) {
            if (!sleep(std::min(left, kLookEvery))) return false;
            if (!look || on_the_way(router_) == told) continue;
            told = !told;
            why_ = told ? "" : "the internet is not reached through a home router";
            say(told ? PortMapResult::State::kOpen : PortMapResult::State::kNone);
        }
        return true;
    }
    void say(PortMapResult::State s) {
        PortMapResult r;
        r.state = s;
        if (s == PortMapResult::State::kOpen) r.external = external_, r.router = router_, r.detail = how_;
        else r.detail = why_;
        const std::lock_guard lock(mutex_);
        result_ = std::move(r);
    }
    // waits for the socket; false: the time is up, or the game closed this (removing: it still waits)
    bool until(Sock s, bool write, Deadline d) const {
        while (Clock::now() < d && (removing_ || !closing_))
            if (ready(s, write, kSlice)) return true;
        return false;
    }
    bool take(uint32_t external_port, const uint8_t ip[4]) {
        const Address a = Address::ipv4(ip[0], ip[1], ip[2], ip[3], static_cast<uint16_t>(external_port));
        if (external_port == 0 || (!a.is_public() && !config_.any_external)) return false;
        external_ = a;
        return true;
    }
    void because(const std::string& why) { why_ += (why_.empty() ? "" : "; ") + why; }

    void search() {
        why_.clear();
        const Address route = config_.gateway.valid() ? config_.gateway : default_gateway();
        if (!config_.gateway.valid() && !config_.ssdp.valid() && !(route.valid() && on_the_way(route))) {
            // (no router of its own on the way out: a VPN, whose user would be given away by the home's address, or no network)
            because("the internet is not reached through a home router");
            say(PortMapResult::State::kNone);
            return;
        }
        open_ = (route.valid() && try_pcp(route)) || (!closing_ && try_upnp(route));
        if (why_.empty()) because("no router answered");
        say(open_ ? PortMapResult::State::kOpen : PortMapResult::State::kNone);
    }

    // whether this machine reaches the internet from the address it has on the router's side
    static bool on_the_way(Address router) {
        router.port = 9;
        const Address inside = local_towards(router), out = local_towards(Address::ipv4(8, 8, 8, 8, 9));  // (nothing is sent)
        return inside.valid() && same_host(inside, out);
    }

    // --- PCP and NAT-PMP: one datagram each way, to the router's port 5351 ---

    enum class Pcp { kSilent, kOpen, kRefused, kOldVersion };

    // the request, again at 250 and 750 ms, until `fits` takes an answer
    template <typename Fits>
    bool ask(Sock s, const uint8_t* data, size_t size, Fits fits) {
        const Deadline start = Clock::now();
        for (const int again : {250, 750, 1'250}) {
            send(s, reinterpret_cast<const char*>(data), static_cast<int>(size), 0);
            while (until(s, false, start + milliseconds(again))) {
                uint8_t in[1100];
                const auto n = recv(s, reinterpret_cast<char*>(in), sizeof in, 0);
                if (n > 0 && fits(in, static_cast<size_t>(n))) return true;
                if (n < 0 && !would_block()) return false;  // (nobody listens there: ICMP said so)
            }
            if (closing_ && !removing_) return false;
        }
        return false;
    }

    void put_mapped(uint8_t* p, const Address& a) {
        std::memset(p, 0, 16);
        p[10] = p[11] = 0xff;
        std::memcpy(p + 12, a.bytes, 4);
    }

    // the router opened it (or closed it, lease 0); for longer than asked is not what a crash may leave behind
    bool granted(uint32_t seconds, uint32_t lease) {
        granted_ = lease != 0;
        too_long_ = seconds > lease;
        lease_ = std::max(std::min(seconds, lease), std::min(kMinLease, config_.lease_s));
        return !too_long_;
    }

    Pcp pcp(const Address& router, uint32_t lease) {
        Socket s(SOCK_DGRAM);
        if (!s || s.connect_to(router) != 0) return Pcp::kSilent;
        uint8_t q[60] = {};
        q[0] = 2;  // version
        q[1] = 1;  // MAP
        put32(q + 4, lease);
        put_mapped(q + 8, s.local());
        std::memcpy(q + 24, nonce_, sizeof nonce_);
        q[36] = 17;  // UDP
        put16(q + 40, config_.port);
        put16(q + 42, external_.valid() ? external_.port : config_.port);
        put_mapped(q + 44, external_);
        Pcp r = Pcp::kSilent;
        ask(s.s, q, sizeof q, [&](const uint8_t* a, size_t n) {
            if (n >= 4 && a[0] == 0) return r = Pcp::kOldVersion, true;  // (NAT-PMP's own answer to a version it lacks)
            if (n < 24 || a[0] != 2 || a[1] != 0x81) return false;
            if (a[3] != 0) return r = a[3] == 1 ? Pcp::kOldVersion : Pcp::kRefused, true;
            if (n < 60 || std::memcmp(a + 24, nonce_, sizeof nonce_) != 0 || a[36] != 17 || get16(a + 40) != config_.port) return false;
            static const uint8_t v4[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
            const bool ok = std::memcmp(a + 44, v4, 12) == 0 && take(get16(a + 42), a + 56);
            if (!ok) private_outside_ = true;
            return r = granted(get32(a + 4), lease) && ok ? Pcp::kOpen : Pcp::kRefused, true;
        });
        return r;
    }

    Pcp natpmp(const Address& router, uint32_t lease) {
        Socket s(SOCK_DGRAM);
        if (!s || s.connect_to(router) != 0) return Pcp::kSilent;
        uint8_t ip[4] = {};
        Pcp r = Pcp::kSilent;
        if (lease != 0) {
            const uint8_t q[2] = {0, 0};
            ask(s.s, q, sizeof q, [&](const uint8_t* a, size_t n) {
                if (n < 4 || a[0] != 0 || a[1] != 128) return false;
                if (get16(a + 2) != 0) return r = Pcp::kRefused, true;
                if (n < 12) return false;
                std::memcpy(ip, a + 8, 4);
                return r = Pcp::kOpen, true;
            });
            if (r != Pcp::kOpen) return r;
            if (!Address::ipv4(ip[0], ip[1], ip[2], ip[3], 1).is_public() && !config_.any_external) {
                private_outside_ = true;
                return Pcp::kRefused;
            }
        }
        uint8_t q[12] = {};
        q[1] = 1;  // map UDP
        put16(q + 4, config_.port);
        put16(q + 6, lease == 0 ? 0 : external_.valid() ? external_.port : config_.port);
        put32(q + 8, lease);
        r = Pcp::kSilent;
        ask(s.s, q, sizeof q, [&](const uint8_t* a, size_t n) {
            if (n < 4 || a[0] != 0 || a[1] != 129) return false;
            if (get16(a + 2) != 0) return r = Pcp::kRefused, true;
            if (n < 16 || get16(a + 8) != config_.port) return false;
            return r = lease == 0 || (granted(get32(a + 12), lease) && take(get16(a + 10), ip)) ? Pcp::kOpen : Pcp::kRefused, true;
        });
        return r;
    }

    bool try_pcp(Address router) {
        if (router.port == 0) router.port = 5351;
        if (!crypto::random_bytes(nonce_, sizeof nonce_)) return false;
        private_outside_ = false;
        const auto use = [&](const char* name, Pcp (Mapping::*request)(const Address&, uint32_t)) {
            granted_ = too_long_ = false;
            remove_ = [this, router, request] {  // (set before asking: an answer that got lost may have opened it)
                removing_ = true;
                (this->*request)(router, 0);
                removing_ = false;
            };
            const Pcp r = (this->*request)(router, config_.lease_s);
            if (r == Pcp::kOpen) {
                how_ = name;
                router_ = router;
                renew_ = [this, router, request] {
                    if (!config_.gateway.valid() && !on_the_way(router)) return false;  // (a VPN since then)
                    return open_ = (this->*request)(router, config_.lease_s) == Pcp::kOpen;
                };
                return r;
            }
            if (r == Pcp::kRefused) because(std::string(name) + (private_outside_ ? ": " + std::string(kBehindAnother) : too_long_ ? ": opens ports for longer than asked" : ": refused"));
            if (r == Pcp::kRefused && granted_) remove_();
            if (r != Pcp::kSilent || !closing_) remove_ = nullptr;
            return r;
        };
        Pcp r = use("PCP", &Mapping::pcp);
        if (r == Pcp::kOldVersion) r = use("NAT-PMP", &Mapping::natpmp);
        return r == Pcp::kOpen;
    }

    // --- UPnP: found by multicast (SSDP), described and commanded over HTTP ---

    bool http(const Address& host, const std::string& request, int& status, std::string& body, int ms) {
        Socket s(SOCK_STREAM);
        if (!s) return false;
        const Deadline d = in(ms);
        if (s.connect_to(host) != 0 && !would_block()) return false;
        if (!until(s.s, true, d)) return false;
        int flags = 0;
#if defined(MSG_NOSIGNAL)
        flags = MSG_NOSIGNAL;
#endif
        for (size_t sent = 0; sent < request.size();) {
            const auto n = send(s.s, request.data() + sent, static_cast<int>(request.size() - sent), flags);
            if (n > 0) sent += static_cast<size_t>(n);
            else if (!would_block() || !until(s.s, true, d)) return false;
        }
        std::string in;
        for (;;) {
            char buf[4096];
            if (!until(s.s, false, d)) break;  // (what came is judged below)
            const auto n = recv(s.s, buf, sizeof buf, 0);
            if (n == 0) break;
            if (n < 0) {
                if (would_block()) continue;
                break;  // (a reset after the answer: what came is judged below)
            }
            in.append(buf, static_cast<size_t>(n));
            if (in.size() > kMaxResponse) return false;
            if (whole(in)) break;  // (a router that keeps the connection open)
        }
        return portmap::parse_http(in, status, body);
    }
    // whether a response that says its length is all there
    static bool whole(const std::string& in) {
        const size_t head = in.find("\r\n\r\n");
        if (head == std::string::npos) return false;
        std::string h = in.substr(0, head);
        std::transform(h.begin(), h.end(), h.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
        if (h.find("\r\ntransfer-encoding:") != std::string::npos) return in.size() >= 5 && in.compare(in.size() - 5, 5, "0\r\n\r\n") == 0;
        const size_t at = h.find("\r\ncontent-length:");
        if (at == std::string::npos) return false;
        const char* const number = h.c_str() + at + 17;
        char* end = nullptr;
        const unsigned long length = std::strtoul(number, &end, 10);
        return end != number && in.size() - head - 4 >= length;  // (unreadable: until the router closes)
    }

    static std::string host_header(const Url& u) { return "Host: " + u.host.to_string() + "\r\n"; }

    // the UPnP error code of the answer: 0 done, -1 no answer
    int soap(const portmap::Service& s, const std::string& action, const std::string& arguments, std::string& body, int ms = 3'000) {
        const std::string xml =
            "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
            "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" + action + " xmlns:u=\"" + s.type + "\">" +
            arguments + "</u:" + action + "></s:Body></s:Envelope>\r\n";
        const std::string request = "POST " + s.control.path + " HTTP/1.1\r\n" + host_header(s.control) +
                                    "User-Agent: rac-engine UPnP/1.1\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"" + s.type +
                                    "#" + action + "\"\r\nConnection: close\r\nContent-Length: " + std::to_string(xml.size()) + "\r\n\r\n" + xml;
        int status = 0;
        if (!http(s.control.host, request, status, body, ms)) return -1;
        if (status == 200) return 0;
        std::string code;
        const int n = portmap::xml_text(body, "errorCode", code) ? std::atoi(code.c_str()) : 0;
        return n > 0 ? n : status > 0 ? status : -1;
    }
    static std::string argument(const char* name, const std::string& value) {
        return std::string("<") + name + ">" + value + "</" + name + ">";
    }
    static std::string which(uint32_t external_port) {
        return argument("NewRemoteHost", "") + argument("NewExternalPort", std::to_string(external_port)) + argument("NewProtocol", "UDP");
    }

    std::vector<Url> find_routers(const Address& route) {
        std::vector<Url> found;
        Socket s(SOCK_DGRAM);
        if (!s) return found;
        const Address group = config_.ssdp.valid() ? config_.ssdp : Address::ipv4(239, 255, 255, 250, 1900);
        if (!config_.ssdp.valid() && route.valid()) {
            // (by the interface the router is on, not a virtual one's)
            Address r = route;
            if (r.port == 0) r.port = 1900;
            const Address mine = local_towards(r);
            in_addr from;
            std::memcpy(&from, mine.bytes, 4);
            if (mine.valid()) setsockopt(s.s, IPPROTO_IP, IP_MULTICAST_IF, reinterpret_cast<const char*>(&from), sizeof from);
        }
        const sockaddr_in to = to_sockaddr(group);
        const auto search = [&] {
            for (const char* target : {"urn:schemas-upnp-org:device:InternetGatewayDevice:1", "urn:schemas-upnp-org:device:InternetGatewayDevice:2",
                                       "urn:schemas-upnp-org:service:WANIPConnection:1", "urn:schemas-upnp-org:service:WANPPPConnection:1"}) {
                const std::string q = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\nST: " +
                                      std::string(target) + "\r\n\r\n";
                sendto(s.s, q.data(), static_cast<int>(q.size()), 0, reinterpret_cast<const sockaddr*>(&to), sizeof to);
            }
        };
        search();
        const Deadline again = in(600);
        Deadline end = in(2'000);
        bool repeated = false;
        while (found.size() < 4) {
            if (!until(s.s, false, repeated ? end : std::min(again, end))) {
                if (closing_ || Clock::now() >= end) break;
                if (!repeated) search();
                repeated = true;
                continue;
            }
            char buf[2048];
            sockaddr_in from;
            socklen_t len = sizeof from;
            const auto n = recvfrom(s.s, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &len);
            Url u;
            if (n <= 0 || !portmap::parse_ssdp({buf, static_cast<size_t>(n)}, u)) continue;
            // only the router (another device could say it is one), and only its own page
            const Address sender = from_sockaddr(from);
            if (!same_host(sender, u.host) || !same_host(sender, config_.ssdp.valid() ? config_.ssdp : route)) continue;
            if (std::any_of(found.begin(), found.end(), [&](const Url& f) { return f.host == u.host && f.path == u.path; })) continue;
            found.push_back(std::move(u));
            end = std::min(end, in(250));  // (another router's answer: little later)
        }
        return found;
    }

    // renewing: the port is this mapping's own already
    bool upnp_open(const portmap::Service& s, const Address& mine, std::string& why, bool renewing) {
        std::string body, text;
        std::string me = mine.to_string();
        me.resize(me.rfind(':'));
        if (soap(s, "GetExternalIPAddress", "", body) != 0 || !portmap::xml_text(body, "NewExternalIPAddress", text)) {
            why = "no external address";
            return false;
        }
        const Address outside = Address::parse(text + ":1");
        if (outside.family != Address::Family::kIpv4 || (!outside.is_public() && !config_.any_external)) {
            why = outside.family == Address::Family::kIpv4 ? (std::memcmp(outside.bytes, "\0\0\0\0", 4) == 0 ? "not connected" : kBehindAnother)
                                                           : "no external address";
            return false;
        }
        uint32_t port = external_.valid() ? external_.port : config_.port;
        why = "no free port";
        for (int tries = 0; tries < 4 && !closing_; ++tries) {
            // (some routers give a port in use to whoever asks last. One that is open is left alone, another machine's or this
            // one's: another program's, or the player's own, that would go with this mapping. A crashed game's is taken over)
            const auto entry = [&](const char* name) { return portmap::xml_text(body, name, text) ? text : std::string(); };
            const int have = renewing ? 714 : soap(s, "GetSpecificPortMappingEntry", which(port), body);
            const bool others = have == 0 && (entry("NewInternalClient") != me || entry("NewInternalPort") != std::to_string(config_.port) ||
                                              entry("NewPortMappingDescription") != kName || entry("NewLeaseDuration") == "0");
            int code = 718;  // ConflictInMappingEntry
            if (!others) {
                remove_ = [this, s, port] {
                    std::string answer;
                    removing_ = true;
                    soap(s, "DeletePortMapping", which(port), answer, 1'000);
                    removing_ = false;
                };
                code = soap(s, "AddPortMapping",
                            which(port) + argument("NewInternalPort", std::to_string(config_.port)) + argument("NewInternalClient", me) +
                                argument("NewEnabled", "1") + argument("NewPortMappingDescription", kName) +
                                argument("NewLeaseDuration", std::to_string(config_.lease_s)),
                            body);
                // (some routers take a time and ignore it: open for good is not what was asked)
                if (code == 0 && !renewing && soap(s, "GetSpecificPortMappingEntry", which(port), body) == 0 && entry("NewLeaseDuration") == "0")
                    code = 725;
                if (code == 0 && take(port, outside.bytes)) {
                    lease_ = config_.lease_s;
                    return true;
                }
                if (code == 725) remove_();
                if (code != -1) remove_ = nullptr;
            }
            if (code == 725) {  // OnlyPermanentLeasesSupported
                why = "only opens ports for good";
                return false;
            }
            if (code != 718 && code != 501) {  // (501: ActionFailed, some routers' word for a port in use)
                why = code == -1 ? "no answer" : "refused (" + std::to_string(code) + ")";
                return false;
            }
            if (code == 501) why = "refused (501)";
            renewing = false;
            uint16_t any = 0;
            if (!crypto::random_bytes(&any, sizeof any)) break;
            port = 49152u + any % 16384u;
        }
        return false;
    }

    bool try_upnp(const Address& route) {
        for (const Url& at : find_routers(route)) {
            int status = 0;
            std::string xml, why = "no answer";
            const Address mine = local_towards(at.host);
            if (!mine.valid()) continue;
            if (http(at.host, "GET " + at.path + " HTTP/1.1\r\n" + host_header(at) + "User-Agent: rac-engine UPnP/1.1\r\nConnection: close\r\n\r\n",
                     status, xml, 3'000) && status == 200) {
                why = "not a router";
                for (const portmap::Service& s : portmap::parse_description(xml, at)) {
                    if (closing_) return false;
                    if (upnp_open(s, mine, why, false)) {
                        how_ = "UPnP";
                        router_ = at.host;
                        renew_ = [this, s, mine, router = at.host] {
                            // (another address now, or a VPN: the port would lead to whoever has the old one)
                            if (!same_host(local_towards(router), mine) || (!config_.ssdp.valid() && !on_the_way(router))) return false;
                            std::string no;
                            return open_ = upnp_open(s, mine, no, true);
                        };
                        return true;
                    }
                    if (remove_) remove_(), remove_ = nullptr;  // (asked, not answered)
                }
            }
            because("UPnP: " + why);
        }
        return false;
    }

    static constexpr const char* kName = "RAC Native";
    static constexpr const char* kBehindAnother = "the router is itself behind another NAT (the provider's)";

    const PortMapConfig config_;
    // the worker's alone
    Address external_, router_;
    std::string how_, why_;
    uint8_t nonce_[12] = {};
    uint32_t lease_ = 0;
    bool open_ = false, private_outside_ = false, granted_ = false, too_long_ = false, removing_ = false;
    std::function<bool()> renew_;
    std::function<void()> remove_;  // set while the router may have the port open
    // shared
    std::atomic<bool> closing_{false};
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    PortMapResult result_;
};

// a mapping and its thread
struct Running {
    explicit Running(const PortMapConfig& c) : mapping(c) {}
    Mapping mapping;
    bool done = false, counted = false;  // under Closing's mutex

    void close() {
        Closing& all = Closing::all();
        {
            const std::lock_guard lock(all.mutex);
            if (done || counted) return;
            counted = true;
            ++all.count;
        }
        mapping.close();
        const std::lock_guard lock(all.mutex);  // (one still waiting for another's removal)
        all.changed.notify_all();
    }
};

// those of this process: a program that ends with a game open closes them, and waits a second at most
class Live {
public:
    static Live& all() {
        static Live* const live = new Live;  // (never destroyed, as Closing)
        struct AtExit {
            ~AtExit() {
                all().close();
                Closing::all().wait(milliseconds(1'000));
            }
        };
        static const AtExit at_exit;
        return *live;
    }
    void add(const std::shared_ptr<Running>& r) {
        const std::lock_guard lock(mutex_);
        running_.erase(std::remove_if(running_.begin(), running_.end(), [](const auto& w) { return w.expired(); }), running_.end());
        running_.push_back(r);
    }

private:
    void close() {
        std::vector<std::weak_ptr<Running>> running;
        {
            const std::lock_guard lock(mutex_);
            running = running_;
        }
        for (const auto& w : running)
            if (const auto r = w.lock()) r->close();
    }
    std::mutex mutex_;
    std::vector<std::weak_ptr<Running>> running_;
};

class Worker final : public PortMapper {
public:
    explicit Worker(const PortMapConfig& config) : running_(std::make_shared<Running>(config)) {
        Live::all().add(running_);
        std::thread([r = running_] {
            try {
                r->mapping.work();
            } catch (const std::exception&) {  // (no memory: the game goes on, the router's time runs out)
            }
            Closing& all = Closing::all();
            const std::lock_guard lock(all.mutex);
            r->done = true;
            if (r->counted) --all.count;
            all.changed.notify_all();
        }).detach();
    }
    ~Worker() override { running_->close(); }
    PortMapResult result() const override { return running_->mapping.result(); }

private:
    std::shared_ptr<Running> running_;
};

}  // namespace

std::unique_ptr<PortMapper> open_port_mapper(const PortMapConfig& config) {
    try {
        return std::make_unique<Worker>(config);
    } catch (const std::exception&) {  // (no thread to be had)
        return nullptr;
    }
}

#endif

}  // namespace rac::net
