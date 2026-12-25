#pragma once
// rac/net/address.h - where a packet goes: an IPv4 or IPv6 address and a port, or a loopback network's endpoint number
// (tests). Plain value, comparable and hashable.
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>

namespace rac::net {

struct Address {
    enum class Family : uint8_t { kNone = 0, kIpv4 = 1, kIpv6 = 2, kLoopback = 3, kRelay = 4 };

    Family family = Family::kNone;
    uint8_t bytes[16] = {};  // IPv4: the first 4, network order; IPv6: all 16; loopback, relay: the number, little-endian
    uint16_t port = 0;       // host order

    static Address ipv4(uint8_t a, uint8_t b, uint8_t c, uint8_t d, uint16_t port);
    static Address loopback(uint32_t endpoint, uint16_t port = 0);
    static Address relay(uint32_t id);  // a client of a relay (relay.h), by the id the relay gave it
    // "1.2.3.4:5", "[::1]:5", "loop:3"; an empty Address (family kNone) when it is none of them
    static Address parse(const std::string& text);

    // who this address counts as where a limit is per household: an IPv4 address without its port, an IPv6 /64
    Address network() const;

    bool valid() const { return family != Family::kNone; }
    // IPv4 only (any other: false): one the internet routes to, and one of a home network (or this machine's link)
    bool is_public() const;
    bool is_private() const;
    std::string to_string() const;
    uint64_t hash() const;  // keyed anew in each process, so nobody can choose addresses that collide

    friend bool operator==(const Address& a, const Address& b) {
        return a.family == b.family && a.port == b.port && std::memcmp(a.bytes, b.bytes, sizeof a.bytes) == 0;
    }
    friend bool operator!=(const Address& a, const Address& b) { return !(a == b); }
};

struct AddressHash {
    size_t operator()(const Address& a) const { return static_cast<size_t>(a.hash()); }
};

}  // namespace rac::net
