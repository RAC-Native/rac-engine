#pragma once
// rac/net/portmap.h - the game's UDP port opened on the player's own router (docs/online.md 9.33), so that players the NATs
// would keep apart still reach each other directly instead of through the relay. Three protocols, the first the router
// answers: PCP (RFC 6887), NAT-PMP (RFC 6886), UPnP's Internet Gateway Device (WANIPConnection / WANPPPConnection).
//
// All of it runs on a thread of its own: open, result() and the destructor never wait. One port, UDP, to this machine only;
// for ten minutes at a time, renewed while the object lives and removed when it goes (a crash: the router drops it when the
// time is up; a router that only opens ports for good is left alone). A router's answers are data from the network: sizes,
// counts and characters are bounded, and only the default route's router is listened to, not any device that says it is one.
// Not behind a VPN: the way to the internet must be the router's own. A port that is already open, another program's or put
// there by the player, is never touched.
//
// What comes in by the open port comes from anyone: relay.h lets only the session's own players through.
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "address.h"

namespace rac::net {

struct PortMapResult {
    enum class State { kSearching, kOpen, kNone };
    State state = State::kSearching;
    Address external;    // kOpen: where the router takes datagrams for this machine
    Address router;      // kOpen: the router, on this side (its own address is not a player's: relay.h)
    std::string detail;  // kOpen: the protocol ("UPnP"); kNone: why not, for a log (never an address)
};

class PortMapper {
public:
    virtual ~PortMapper() = default;
    virtual PortMapResult result() const = 0;
};

struct PortMapConfig {
    uint16_t port = 0;           // the local UDP port
    uint32_t lease_s = 600;
    Address gateway;             // PCP's and NAT-PMP's server; empty: the default route's router, port 5351
    Address ssdp;                // where UPnP routers are asked for; empty: 239.255.255.250:1900
    bool any_external = false;   // tests: an external address that is not a public one is taken too
};

// nullptr where the platform has none of this (the Wii U)
std::unique_ptr<PortMapper> open_port_mapper(const PortMapConfig& config);

// the pieces that read what a router sent (tests)
namespace portmap {

struct Url {
    Address host;      // an IPv4 address and a port (names are refused)
    std::string path;  // from '/', printable, no spaces
};
bool parse_url(std::string_view text, Url& out);
// a path or an http URL as found in a description from `base`: the same host only
bool join_url(const Url& base, std::string_view text, Url& out);
bool parse_ssdp(std::string_view datagram, Url& location);

struct Service {
    const char* type;  // one of ours, never the router's text
    Url control;
};
std::vector<Service> parse_description(std::string_view xml, const Url& from);
// the text of the first element of that name (any prefix), its entities decoded; false: none, or longer than 256
bool xml_text(std::string_view xml, std::string_view name, std::string& out);
// an HTTP response, whole: its status and its body (chunked or not); false: not one
bool parse_http(std::string_view response, int& status, std::string& body);

}  // namespace portmap
}  // namespace rac::net
