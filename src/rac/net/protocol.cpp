// rac::net's handshake values: Hello, negotiation, the cookie (see protocol.h), and Address.
#include "protocol.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <map>

#include "crypto.h"

namespace rac::net {

const char* reason_name(Reason r) {
    switch (r) {
        case Reason::kNone: return "none";
        case Reason::kVersion: return "protocol version";
        case Reason::kGame: return "another game";
        case Reason::kCapability: return "missing capability";
        case Reason::kFull: return "full";
        case Reason::kNotListening: return "not listening";
        case Reason::kTimeout: return "timeout";
        case Reason::kLocalClose: return "closed here";
        case Reason::kRemoteClose: return "closed by the peer";
        case Reason::kRejected: return "rejected";
        case Reason::kKicked: return "kicked";
        case Reason::kSessionFull: return "the session is full";
        case Reason::kSessionRunning: return "the game has started";
        case Reason::kSessionClosed: return "the host closed the session";
    }
    return "unknown";
}

uint16_t Negotiation::version_of(const std::string& id) const {
    for (const Capability& c : agreed)
        if (c.id == id) return c.version;
    return 0;
}

Negotiation negotiate(const Hello& a, const Hello& b) {
    Negotiation n;
    if (a.game_id != b.game_id) {
        n.reason = Reason::kGame;
        return n;
    }
    // (by id; a duplicated id counts once, at its highest version, required if any copy is)
    auto index = [](const Hello& h) {
        std::map<std::string, Capability> m;
        for (const Capability& c : h.capabilities) {
            auto [it, fresh] = m.emplace(c.id, c);
            if (!fresh) {
                it->second.version = std::max(it->second.version, c.version);
                it->second.required = it->second.required || c.required;
            }
        }
        return m;
    };
    const auto ma = index(a), mb = index(b);
    // a required capability the other side lacks: the first such id in order, so both sides name the same one
    std::string missing;
    for (const auto* pair : {&ma, &mb}) {
        const auto& own = *pair;
        const auto& other = pair == &ma ? mb : ma;
        for (const auto& [id, c] : own)
            if (c.required && other.find(id) == other.end() && (missing.empty() || id < missing)) missing = id;
    }
    if (!missing.empty()) {
        n.reason = Reason::kCapability;
        n.detail = missing;
        return n;
    }
    for (const auto& [id, c] : ma) {
        auto it = mb.find(id);
        if (it == mb.end()) continue;
        Capability agreed;
        agreed.id = id;
        agreed.version = std::min(c.version, it->second.version);
        agreed.required = c.required || it->second.required;
        n.agreed.push_back(agreed);
    }
    return n;
}

void write_hello(Writer& w, const Hello& h) {
    w.u32(h.game_id);
    w.str(std::string_view(h.build).substr(0, kMaxBuildSize));
    const size_t count = std::min(h.capabilities.size(), kMaxCapabilities);
    w.varint(count);
    for (size_t i = 0; i < count; ++i) {
        const Capability& c = h.capabilities[i];
        w.str(std::string_view(c.id).substr(0, kMaxCapabilityIdSize));
        w.u16(c.version);
        w.u8(c.required ? 1 : 0);
    }
}

bool read_hello(Reader& r, Hello& h) {
    h = Hello{};
    h.game_id = r.u32();
    h.build = r.str(kMaxBuildSize);
    const uint64_t count = r.varint();
    if (!r.ok() || count > kMaxCapabilities) return false;
    for (uint64_t i = 0; i < count && r.ok(); ++i) {
        Capability c;
        c.id = r.str(kMaxCapabilityIdSize);
        c.version = r.u16();
        const uint8_t flags = r.u8();
        c.required = (flags & 1) != 0;  // (other bits: later minors; ignored)
        h.capabilities.push_back(std::move(c));
    }
    return r.ok();
}

// SipHash-2-4 (Aumasson and Bernstein, 2012), the reference algorithm.
uint64_t siphash24(const uint8_t key[16], const void* data, size_t size) {
    auto rd = [](const uint8_t* p) {
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v |= static_cast<uint64_t>(p[i]) << (8 * i);
        return v;
    };
    auto rotl = [](uint64_t x, int b) { return (x << b) | (x >> (64 - b)); };
    const uint64_t k0 = rd(key), k1 = rd(key + 8);
    uint64_t v0 = 0x736f6d6570736575ULL ^ k0, v1 = 0x646f72616e646f6dULL ^ k1;
    uint64_t v2 = 0x6c7967656e657261ULL ^ k0, v3 = 0x7465646279746573ULL ^ k1;
    auto round = [&] {
        v0 += v1; v1 = rotl(v1, 13); v1 ^= v0; v0 = rotl(v0, 32);
        v2 += v3; v3 = rotl(v3, 16); v3 ^= v2;
        v0 += v3; v3 = rotl(v3, 21); v3 ^= v0;
        v2 += v1; v1 = rotl(v1, 17); v1 ^= v2; v2 = rotl(v2, 32);
    };
    const auto* p = static_cast<const uint8_t*>(data);
    const size_t whole = size & ~static_cast<size_t>(7);
    for (size_t i = 0; i < whole; i += 8) {
        const uint64_t m = rd(p + i);
        v3 ^= m;
        round();
        round();
        v0 ^= m;
    }
    uint64_t last = static_cast<uint64_t>(size & 0xff) << 56;
    for (size_t i = 0; i < (size & 7); ++i) last |= static_cast<uint64_t>(p[whole + i]) << (8 * i);
    v3 ^= last;
    round();
    round();
    v0 ^= last;
    v2 ^= 0xff;
    round();
    round();
    round();
    round();
    return v0 ^ v1 ^ v2 ^ v3;
}

uint64_t handshake_cookie(const uint8_t key[16], const Address& from, uint64_t nonce, uint64_t bucket) {
    std::vector<uint8_t> buf;
    Writer w(buf);
    w.u8(static_cast<uint8_t>(from.family));
    w.bytes(from.bytes, sizeof from.bytes);
    w.u16(from.port);
    w.u64(nonce);
    w.u64(bucket);
    return siphash24(key, buf.data(), buf.size());
}

// --- Address ---

Address Address::ipv4(uint8_t a, uint8_t b, uint8_t c, uint8_t d, uint16_t port) {
    Address r;
    r.family = Family::kIpv4;
    r.bytes[0] = a;
    r.bytes[1] = b;
    r.bytes[2] = c;
    r.bytes[3] = d;
    r.port = port;
    return r;
}

Address Address::loopback(uint32_t endpoint, uint16_t port) {
    Address r;
    r.family = Family::kLoopback;
    for (int i = 0; i < 4; ++i) r.bytes[i] = static_cast<uint8_t>(endpoint >> (8 * i));
    r.port = port;
    return r;
}

Address Address::relay(uint32_t id) {
    Address r = loopback(id);
    r.family = Family::kRelay;
    return r;
}

namespace {
bool parse_port(const std::string& s, uint16_t& port) {
    if (s.empty() || s.size() > 5) return false;
    unsigned v = 0;
    for (char ch : s) {
        if (ch < '0' || ch > '9') return false;
        v = v * 10 + static_cast<unsigned>(ch - '0');
    }
    if (v > 65535) return false;
    port = static_cast<uint16_t>(v);
    return true;
}
int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
// RFC 4291 text form, with one "::" at most; no embedded IPv4 tail
bool parse_ipv6(const std::string& s, uint8_t out[16]) {
    uint16_t head[8], tail[8];
    int nh = 0, nt = 0;
    bool gap = false;
    size_t i = 0;
    if (s.rfind("::", 0) == 0) {
        gap = true;
        i = 2;
    }
    while (i < s.size()) {
        int v = 0, digits = 0;
        while (i < s.size() && hexval(s[i]) >= 0 && digits < 5) {
            v = v * 16 + hexval(s[i]);
            ++i;
            ++digits;
        }
        if (digits == 0 || digits > 4) return false;
        if (gap) {
            if (nt == 8) return false;
            tail[nt++] = static_cast<uint16_t>(v);
        } else {
            if (nh == 8) return false;
            head[nh++] = static_cast<uint16_t>(v);
        }
        if (i == s.size()) break;
        if (s[i] != ':') return false;
        ++i;
        if (i < s.size() && s[i] == ':') {
            if (gap) return false;
            gap = true;
            ++i;
        } else if (i == s.size()) {
            return false;
        }
    }
    if (gap ? nh + nt > 7 : nh != 8) return false;
    uint16_t words[8] = {};
    for (int k = 0; k < nh; ++k) words[k] = head[k];
    for (int k = 0; k < nt; ++k) words[8 - nt + k] = tail[k];
    for (int k = 0; k < 8; ++k) {
        out[2 * k] = static_cast<uint8_t>(words[k] >> 8);
        out[2 * k + 1] = static_cast<uint8_t>(words[k]);
    }
    return true;
}
}  // namespace

Address Address::parse(const std::string& text) {
    Address r;
    if (text.rfind("loop:", 0) == 0) {
        uint16_t n = 0;
        if (!parse_port(text.substr(5), n)) return {};
        return loopback(n);
    }
    if (!text.empty() && text[0] == '[') {
        const size_t close = text.find("]:");
        if (close == std::string::npos) return {};
        if (!parse_ipv6(text.substr(1, close - 1), r.bytes) || !parse_port(text.substr(close + 2), r.port)) return {};
        r.family = Family::kIpv6;
        return r;
    }
    const size_t colon = text.rfind(':');
    if (colon == std::string::npos || !parse_port(text.substr(colon + 1), r.port)) return {};
    unsigned part[4];
    int n = 0;
    size_t i = 0;
    const std::string host = text.substr(0, colon);
    while (n < 4) {
        unsigned v = 0;
        int digits = 0;
        while (i < host.size() && host[i] >= '0' && host[i] <= '9' && digits < 4) {
            v = v * 10 + static_cast<unsigned>(host[i] - '0');
            ++i;
            ++digits;
        }
        if (digits == 0 || digits > 3 || v > 255) return {};
        part[n++] = v;
        if (n < 4) {
            if (i >= host.size() || host[i] != '.') return {};
            ++i;
        }
    }
    if (i != host.size()) return {};
    return ipv4(static_cast<uint8_t>(part[0]), static_cast<uint8_t>(part[1]), static_cast<uint8_t>(part[2]),
                static_cast<uint8_t>(part[3]), r.port);
}

std::string Address::to_string() const {
    char buf[64];
    switch (family) {
        case Family::kIpv4:
            std::snprintf(buf, sizeof buf, "%u.%u.%u.%u:%u", bytes[0], bytes[1], bytes[2], bytes[3], port);
            return buf;
        case Family::kIpv6: {
            std::string s = "[";
            for (int k = 0; k < 8; ++k) {
                std::snprintf(buf, sizeof buf, k ? ":%x" : "%x", (bytes[2 * k] << 8) | bytes[2 * k + 1]);
                s += buf;
            }
            std::snprintf(buf, sizeof buf, "]:%u", port);
            return s + buf;
        }
        case Family::kLoopback:
        case Family::kRelay: {
            const uint32_t n = bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) | (static_cast<uint32_t>(bytes[3]) << 24);
            std::snprintf(buf, sizeof buf, family == Family::kRelay ? "relay:%u" : "loop:%u", n);
            return buf;
        }
        case Family::kNone: break;
    }
    return "none";
}

bool Address::is_private() const {
    const uint8_t a = bytes[0], b = bytes[1];
    return family == Family::kIpv4 && (a == 10 || (a == 172 && (b & 0xf0) == 16) || (a == 192 && b == 168) || (a == 169 && b == 254));
}

bool Address::is_public() const {
    const uint8_t a = bytes[0], b = bytes[1], c = bytes[2];
    if (family != Family::kIpv4 || is_private()) return false;
    if (a == 0 || a == 127 || a >= 224) return false;                          // this host, loopback, multicast and beyond
    if (a == 100 && (b & 0xc0) == 64) return false;                            // carrier-grade NAT (RFC 6598)
    if ((a == 192 && b == 0 && (c == 0 || c == 2)) || (a == 198 && (b & 0xfe) == 18)) return false;  // protocols, examples, benchmarks
    return !((a == 198 && b == 51 && c == 100) || (a == 203 && b == 0 && c == 113));                  // examples
}

Address Address::network() const {
    Address a = *this;
    a.port = 0;
    if (a.family == Family::kIpv6) std::memset(a.bytes + 8, 0, 8);
    return a;
}

uint64_t Address::hash() const {
    static const std::array<uint8_t, 16> key = [] {
        std::array<uint8_t, 16> k{};
        crypto::random_bytes(k.data(), k.size());  // (failing, zeros: an Endpoint and a relay refuse to run then)
        return k;
    }();
    uint8_t buf[19];
    buf[0] = static_cast<uint8_t>(family);
    std::memcpy(buf + 1, bytes, 16);
    buf[17] = static_cast<uint8_t>(port);
    buf[18] = static_cast<uint8_t>(port >> 8);
    return siphash24(key.data(), buf, sizeof buf);
}

}  // namespace rac::net
