#pragma once
// rac/net/relay.h - a relay for players who cannot reach each other directly (docs/online.md section 9.12): a host behind a
// NAT registers with a relay server anyone can run and gets a session code; guests join with the code; the relay forwards
// datagrams between them. The Endpoints above still do their own handshake and encryption end to end: the relay sees only
// sealed packets and who talks to whom. A hostile relay could stand in for the host, though, unless the guest has the host's
// key (host_key.h), from a full code or the network directory.
//
//   host:   auto t = RelayTransport::host(UdpTransport::open(0, true), relay_address);   ... t->ready(), t->code()
//           Session::host(std::move(t), config)                                           (its Endpoint polls it)
//   guest:  auto t = RelayTransport::join(UdpTransport::open(0, true), relay_address, code);
//           poll it until ready() (or failed()), then Session::join(std::move(t), config, t_host_address, now)
//   server: RelayServer relay(UdpTransport::open(port, true), {});  each loop: relay.update(now)
//
// Datagrams that are not the relay's wire (not "RACR") pass through both ways with their real addresses, so one socket
// serves a relayed session and players on the LAN (and its discovery) at once.
//
// The wire (its own magic "RACR", little-endian):
//   REGISTER  (1)  host -> relay:  u64 nonce, padded to 256 bytes           (sent again every 5 s: the keepalive)
//   REGISTERED(2)  relay -> host:  u64 nonce, u32 code, u32 id
//   JOIN      (3)  guest -> relay: u64 nonce, u32 code, padded to 256 bytes  (again every 5 s)
//   JOINED    (4)  relay -> guest: u64 nonce, u32 id, u32 the host's id
//   NOJOIN    (5)  relay -> guest: u64 nonce                                  (no such code, or the session is full)
//   CHALLENGE(13)  relay -> client: u64 nonce, u64 bucket, u64 cookie          (REGISTER or JOIN again, the two after its fields)
//   FORWARD   (6)  client -> relay: u32 to id, the datagram
//   DELIVER   (7)  relay -> client: u32 from id, the datagram
// Hole punching (online.md 9.15): a direct path between two clients, the relay the fallback.
//   PEERINFO  (8)  client -> relay: u32 peer id, padded to 256 bytes
//   PEER      (9)  relay -> both:   u32 the other's id, its public address (u8 family, 16 bytes, u16 port), u64 token
//   PROBE    (10)  client -> client: u32 from id, u32 to id, u64 token     (both send: each opens its own NAT)
//   PROBEACK (11)  client -> client: the same                               (the path works: send direct)
//   DIRECT   (12)  client -> client: u32 from id, the datagram
//   CANDIDATES(14) client -> client, inside a FORWARD: u64 token, u8 count, each an address as in PEER: where the sender's
//                  router takes datagrams for it (its open port: portmap.h). Probed like the address the relay saw; a client
//                  from before it hands it to its Endpoint, which drops it (not its magic), and a relay sees one more forward
// The token (SipHash of the relay's secret, the session and the pair) proves a probe comes from the peer the relay
// introduced, but whoever sees one can send it again from elsewhere. So an answered probe moves only one datagram in four to
// the direct path; the rest follow once the peer's Endpoint has acknowledged one that went that way, and the relay takes over
// again when none was for 3 s, for 30 s at least. A path in use is not moved by probes.
// A forward is delivered only between clients of the same session; a client not heard from for 30 s is forgotten (a host:
// with its session). Nothing is remembered of an address that has not sent back a cookie, and a source that tries many wrong
// codes is not answered for the rest of the minute. Answers are smaller than the padded requests, and a forward is one
// datagram for one, so the relay amplifies nothing.
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "portmap.h"
#include "transport.h"

namespace rac::net {

inline constexpr uint32_t kRelayMagic = 0x52434152;  // "RACR"

class RelayTransport final : public Transport {
public:
    static std::unique_ptr<RelayTransport> host(std::unique_ptr<Transport> inner, const Address& relay, uint64_t seed = 0);
    static std::unique_ptr<RelayTransport> join(std::unique_ptr<Transport> inner, const Address& relay, uint32_t code,
                                                uint64_t seed = 0);

    bool ready() const { return state_ == State::kReady; }
    bool failed() const { return state_ == State::kFailed; }
    bool refused() const { return refused_; }  // failed because the relay knows no such code (or the session is full)
    uint32_t code() const { return code_; }  // the host's, once ready (to show the players)
    Address host_address() const { return Address::relay(host_id_); }

    void poll(uint64_t now_us) override;
    bool send(const Address& to, const uint8_t* data, size_t size) override;
    int receive(Address& from, uint8_t* buf, size_t capacity) override;
    uint32_t last_path(const Address& to) const override;
    void arrived(const Address& to, uint32_t path) override;
    Address local_address() const override { return ready() ? Address::relay(id_) : Address{}; }

    // hole punching (on by default): whether datagrams to that peer go direct now, and how often a direct path was lost
    void set_punching(bool on) { punching_ = on; }
    bool direct(const Address& peer) const;
    size_t direct_peers() const;
    size_t known_peers() const { return peers_.size(); }  // (tests)
    uint64_t fallbacks() const { return fallbacks_; }
    Address peer_public_address(const Address& peer) const;  // as the relay reported it
    Address source(const Address& peer) const override;

    // this machine's port opened on its router (portmap.h; online.md 9.33): `open` is called once the relay answered (a host),
    // or once hole punching alone has not found a path (a guest: then its router is asked for nothing it does not need)
    void set_port_mapping(std::function<std::unique_ptr<PortMapper>()> open);
    // From then on the port may be open to the internet, so only the players of this session (by the relay, or proven by their
    // token) and the home network get through; anyone else's datagram is dropped unanswered, for as long as this lives. Without
    // it a stranger who found the port could join with no code. An empty `open` closes the port again
    void set_strangers(bool on) { strangers_ = on; }  // true: a host who lets anyone join by address (lobby.h, by_address)
    // how a peer is reached, each time it changes, and why: for the log (no address in it)
    struct PathReport {
        Address peer;
        bool direct = false;
        std::string why;
    };
    bool poll_path(PathReport& out);

private:
    enum class State { kStarting, kReady, kFailed };
    struct Peer {
        Address address;     // where to reach it directly: the relay's report, then where its probes come from
        uint64_t token = 0;
        bool info = false;   // the relay introduced it
        bool direct = false;  // a probe was answered: some datagrams go there, all of them once it is proven
        bool proven = false;  // the peer acknowledged one of those
        uint32_t path = 0;    // this try's number, from 1 on
        uint32_t last_path = 0;  // the last datagram's: path, or 0 by the relay
        uint32_t sent = 0;    // while direct and not proven
        uint64_t rest_until = 0;  // a path broke or proved nothing: no probe is listened to before this
        uint64_t asked = 0, probing_since = 0, last_probe = 0;
        uint64_t last_arrived = 0;  // by the direct path
        Address reported;           // the relay's report
        std::vector<Address> candidates;  // the peer's own open ports, as it says
        std::vector<Address> seen;        // where its probes came from: the two sides may choose different ways
        int changes = 0;                  // of candidates (each starts a probing window: bounded)
        uint64_t told = 0;                // ours sent to it
        bool window_said = false;         // this window's end is reported
        std::string said;
        uint64_t heard = 0;         // by any path
    };
    bool knows(const Peer& p, const Address& a) const;
    void tell(uint32_t id, Peer& p);
    void on_candidates(Peer& p, const uint8_t* data, size_t size);
    void update_mapping(uint64_t now);
    void report(uint32_t id, Peer& p, bool direct);
    void ask(uint32_t peer);
    void probe(uint32_t peer, Peer& p, uint8_t kind, const Address& to);
    void punch(uint64_t now);
    RelayTransport(std::unique_ptr<Transport> inner, const Address& relay, bool host, uint32_t code, uint64_t seed);
    void request();

    std::unique_ptr<Transport> inner_;
    Address relay_;
    bool host_;
    State state_ = State::kStarting;
    uint64_t nonce_ = 0;
    uint64_t cookie_bucket_ = 0, cookie_ = 0;  // the relay's, sent with every request once known
    uint32_t code_ = 0, id_ = 0, host_id_ = 0;
    uint64_t started_ = 0, last_request_ = 0, last_answer_ = 0, now_ = 0;
    bool timed_ = false;
    bool punching_ = true;
    bool refused_ = false;
    std::map<uint32_t, Peer> peers_;
    uint64_t fallbacks_ = 0;
    std::function<std::unique_ptr<PortMapper>()> open_mapper_;
    std::unique_ptr<PortMapper> mapper_;
    bool map_wanted_ = false;
    bool guarded_ = false;       // a port was asked for: strangers are dropped
    bool strangers_ = false;     // ... unless the host lets them in
    Address router_;
    size_t dropped_ = 0;         // since the last poll
    bool stranger(const Address& from) const;
    Address open_port_;          // on this machine's router, once open
    std::string mapping_said_;   // the mapper's detail
    std::deque<PathReport> reports_;
};

struct RelayConfig {
    uint64_t expiry_us = 30'000'000;
    size_t max_sessions = 4096;
    size_t max_clients = 64;  // per session, the host included
    size_t max_per_source = 0;  // clients at once from one IPv4 address or IPv6 /64 (players behind one router share it); 0: no limit
    size_t max_per_source_in_session = 16;  // of max_clients, the guests from one such source; 0: no limit
    size_t max_wrong_codes = 30;  // a minute, from one such source; then its JOINs wait for the next. 0: no limit
    uint64_t seed = 0;        // 0: codes from the OS's random source
};

class RelayServer {
public:
    RelayServer(std::unique_ptr<Transport> transport, RelayConfig config);
    bool valid() const { return valid_; }  // false: the OS's random source failed, and it serves nobody
    void update(uint64_t now_us);
    size_t sessions() const { return sessions_.size(); }
    size_t clients() const { return clients_.size(); }
    uint64_t forwarded() const { return forwarded_; }
    uint64_t rejected() const { return rejected_; }
    Transport& transport() { return *transport_; }

private:
    struct Client {
        Address address;
        uint32_t id = 0;
        uint32_t code = 0;
        uint64_t nonce = 0;
        uint64_t last_seen = 0;
        bool is_host = false;
    };
    void on_datagram(const Address& from, const uint8_t* data, size_t size, uint64_t now);
    uint32_t new_code();
    void forget(uint32_t id);
    void remove(const Address& a);

    std::unique_ptr<Transport> transport_;
    RelayConfig config_;
    uint64_t rng_ = 0;
    bool valid_ = true;
    uint8_t secret_[16] = {};  // the cookies' and the punching tokens' key
    uint32_t next_id_ = 1;
    std::unordered_map<Address, Client, AddressHash> clients_;        // by address
    std::unordered_map<uint32_t, Address> by_id_;
    std::unordered_map<Address, size_t, AddressHash> per_source_;     // clients, by source_of() their address
    std::unordered_map<Address, size_t, AddressHash> wrong_codes_;    // this minute's, by source_of()
    uint64_t wrong_codes_since_ = 0;
    std::map<uint32_t, std::vector<uint32_t>> sessions_;              // code -> ids (the host first)
    uint64_t forwarded_ = 0, rejected_ = 0;
};

}  // namespace rac::net
