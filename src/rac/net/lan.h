#pragma once
// rac/net/lan.h - the LAN server list a game's "join a game" menu shows (docs/online.md section 9.13): it asks the local
// network every second which servers of this game are there, and keeps what answered, with its round trip, its players,
// its info blob (the game's: name, mode, map) and whether this build can join it. A server not heard from for a few seconds
// leaves the list. The menu only reads servers() and joins the address of the one picked (Session::join).
//
//   LanBrowser lan(UdpTransport::open(0, false), UdpTransport::broadcast(port), {hello, ...});
//   each frame: lan.update(now); if (lan.revision() != shown) redraw(lan.servers());
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "endpoint.h"

namespace rac::net {

struct LanServer {
    Address address;
    std::string build;
    uint16_t protocol_major = 0, protocol_minor = 0;
    uint16_t players = 0, max_players = 0;  // its connections (a session's members) and its limit
    std::vector<uint8_t> info;             // the server's EndpointConfig::info
    uint64_t rtt_us = 0;                   // from the latest query to its answer
    uint64_t last_seen_us = 0;
    bool compatible = false;               // same protocol major (the game is always the same: others do not answer)
    bool same_build = false;               // same build string (a game may require it through a sim capability)
    bool full() const { return max_players && players >= max_players; }
};

struct LanBrowserConfig {
    Hello hello;                       // this game's (game_id, build); the browser never connects
    uint64_t interval_us = 1'000'000;  // a query this often
    uint64_t expiry_us = 3'500'000;    // a server not heard from for this long is dropped
    uint64_t seed = 0;                 // tests only (see EndpointConfig::seed)
};

class LanBrowser {
public:
    // where: the broadcast address (UdpTransport::broadcast(port)), or one host's address to ask only it
    LanBrowser(std::unique_ptr<Transport> transport, const Address& where, LanBrowserConfig config);
    bool valid() const { return endpoint_.valid(); }

    void update(uint64_t now_us);
    void refresh(uint64_t now_us);  // ask now (a menu's "refresh" button); update() asks on its own anyway
    const std::vector<LanServer>& servers() const { return servers_; }  // in the order first found
    uint64_t revision() const { return revision_; }  // changes whenever servers() does (a server found, changed, gone)

private:
    Endpoint endpoint_;
    Address where_;
    LanBrowserConfig config_;
    std::vector<LanServer> servers_;
    uint64_t last_query_ = 0, revision_ = 0;
    bool queried_ = false;
};

}  // namespace rac::net
