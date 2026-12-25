#pragma once
// rac/net/endpoint.h - one machine's end of rac::net (docs/online.md section 9): its connections, their channels, LAN
// discovery. The same class is a dedicated server, a player's listen server, a client, or a peer of a peer-to-peer session
// (each side listens and connects).
//
//   Endpoint ep(UdpTransport::open(port, true), config);
//   ep.connect(address, now);  ep.send(peer, Channel::kReliable, type, data, size);
//   each frame: ep.update(now); while (ep.poll(event)) ...
//
// Time is the caller's (microseconds, any origin, never going back): nothing reads a clock, so a session runs the same in a
// test, a replay, or a headless server. update() reads every waiting datagram, then resends, acknowledges and sends what
// send() queued since the last update. Nothing blocks and nothing is threaded: one endpoint belongs to one thread.
//
// Channels:
//   kUnreliable  may be lost, duplicated never (a packet seen twice is dropped whole), any order
//   kSequenced   may be lost; per message type, an older one than the last delivered is dropped (positions, input frames)
//   kReliable    every message once, in the order sent, across all reliable types of the connection (send_block's
//                blocks too: a block is pieces on this channel, put together before delivery)
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "crypto.h"
#include "host_key.h"
#include "protocol.h"
#include "transport.h"

namespace rac::net {

enum class Channel : uint8_t { kUnreliable = 0, kSequenced = 1, kReliable = 2 };

using PeerId = uint32_t;
inline constexpr PeerId kNoPeer = 0;

// a Hello larger than this does not fit the handshake's packets
inline constexpr size_t kMaxHelloSize = 700;

struct EndpointConfig {
    Hello hello;
    bool listen = false;        // accept connections (a server, a host, a peer)
    bool discoverable = true;   // when listening: answer LAN discovery
    std::vector<uint8_t> info;  // when listening: what discovery shows (the game's: name, mode, map ...), kMaxInfoSize at most
    size_t max_peers = 32;
    size_t spare_peers = 0;  // connections taken past max_peers, not told to a LAN list: a Session's, for those that have not joined yet
    uint64_t timeout_us = 5'000'000;            // nothing heard for this long: the connection is gone
    uint64_t handshake_retry_us = 250'000;      // a handshake packet sent again after this
    uint64_t keepalive_us = 100'000;            // an empty packet when nothing else was sent for this long
    size_t reliable_window = 256;               // reliable messages in flight per connection (more wait, in order)
    // message types on kSequenced, each way: a place is kept for each, for as long as the connection lasts
    size_t max_sequenced_types = 256;
    // connect(): only to a host that proves it has this key (its host_key(), online.md 9.27), so nobody on the way, a relay
    // either, can stand in for it. Without one the connection is encrypted, but with whoever answered. Not with listen
    std::optional<HostKey> host_key;
    uint64_t seed = 0;  // 0: secrets and keys from the OS's random source. Else from this seed: tests only (predictable keys)
    // optional, when listening: whom this endpoint hears at all. A datagram from an address it refuses is dropped before
    // anything is read or answered, so the sender learns nothing, not even that a game is here; a connected peer is not asked
    // about again
    std::function<bool(const Address&)> hear;
    // optional: a last say on a connection that negotiated (bans, passwords in a capability, a full team ...)
    std::function<bool(const Address&, const Hello&)> accept;
    // optional: the game's own check of the other side's Hello, on both sides of a connection that negotiated: on a host
    // before it accepts a guest, on a guest when the host's ACCEPT arrives. Empty: fine. Else the refusal's detail (at most
    // kMaxDetailSize bytes): the host refuses with Reason::kRejected and it, a guest drops the connection the same way, so
    // the game names the reason on either side (RAC1: another region's disc with a build that cannot play across discs)
    std::function<std::string(const Hello& theirs)> vet;
};

struct PeerStats {
    uint64_t rtt_us = 0;            // smoothed round trip (0 before the first sample)
    uint64_t packets_sent = 0;
    uint64_t packets_received = 0;
    uint64_t packets_acked = 0;
    uint64_t packets_lost = 0;      // sent, and never acknowledged before their slot was reused
    uint64_t packets_duplicate = 0; // received twice (dropped)
    uint64_t messages_resent = 0;
    uint64_t messages_unknown = 0;  // engine types this build does not know, and messages on a channel it does not know
    size_t reliable_pending = 0;    // reliable messages not yet acknowledged
};

struct Event {
    enum class Kind { kConnected, kDisconnected, kMessage, kServerFound };
    Kind kind = Kind::kMessage;
    PeerId peer = kNoPeer;
    Address address;
    Reason reason = Reason::kNone;    // kDisconnected (and a refused connect)
    std::string detail;               // kDisconnected: the refusal's detail (a missing capability's id)
    Channel channel = Channel::kUnreliable;  // kMessage
    uint32_t type = 0;                       // kMessage
    std::vector<uint8_t> data;               // kMessage: the payload; kServerFound: the server's info
    // kServerFound
    uint16_t protocol_major = 0, protocol_minor = 0;
    uint32_t game_id = 0;
    std::string build;
    uint16_t peers = 0, max_peers = 0;
};

class Endpoint {
public:
    Endpoint(std::unique_ptr<Transport> transport, EndpointConfig config);
    ~Endpoint();
    Endpoint(const Endpoint&) = delete;
    Endpoint& operator=(const Endpoint&) = delete;

    // false when the configuration cannot work (error() says why): a Hello too large, no transport
    bool valid() const { return error_.empty(); }
    const std::string& error() const { return error_; }
    // a listening endpoint's own key, made with it: what its guests need to be sure of it (EndpointConfig::host_key)
    HostKey host_key() const;

    PeerId connect(const Address& to, uint64_t now_us);
    // closes it now (the peer is told, three times, with `why`: a close reason, protocol.h); a kDisconnected event follows
    // with kLocalClose
    void disconnect(PeerId peer, uint64_t now_us, Reason why = Reason::kRemoteClose);
    // queues a message (sent at the next update); false: no such connected peer, a payload over kMaxMessageSize, a
    // reliable queue of 32,768 messages (the peer is not keeping up), or a type too many on kSequenced
    bool send(PeerId peer, Channel channel, uint32_t type, const void* data, size_t size);
    void broadcast(Channel channel, uint32_t type, const void* data, size_t size);
    // a message larger than kMaxMessageSize (a state transfer, a custom map), kMaxBlockSize at most, on the reliable channel
    // in order with the peer's other reliable messages; delivered whole as one kMessage of channel kReliable. false: no such
    // connected peer, too large, the peer does not speak engine.block, or the reliable queue is full
    bool send_block(PeerId peer, uint32_t type, const void* data, size_t size);
    // asks every server of this game on that address (a broadcast address: UdpTransport::broadcast(port)) to announce
    void discover(const Address& where, uint64_t now_us);

    void update(uint64_t now_us);
    // the unreliable and sequenced messages given since the update, on their way now instead of at the next update (a frame
    // later in a game: online.md 9.31); nothing for a peer that has none
    void send_now(uint64_t now_us);
    bool poll(Event& out);

    std::vector<PeerId> peers() const;  // the connected ones
    bool connected(PeerId peer) const;
    Address address(PeerId peer) const;
    const Negotiation* negotiation(PeerId peer) const;
    const Hello* remote_hello(PeerId peer) const;
    const PeerStats* stats(PeerId peer) const;
    Transport& transport() { return *transport_; }
    const EndpointConfig& config() const { return config_; }
    // datagrams this endpoint could not read (not ours, malformed, stale): counted, never fatal
    uint64_t rejected_datagrams() const { return rejected_; }

private:
    struct Peer;
    struct Outgoing {
        Channel channel;
        uint32_t type;
        uint16_t id = 0;  // kSequenced: the type's sequence; kReliable: the message id
        std::vector<uint8_t> data;
        uint64_t last_sent = 0;
        bool ever_sent = false;
        uint8_t resends = 0;  // (kReliable: times sent again; each waits twice as long, docs/online.md 9.19)
    };

    void receive_datagram(const Address& from, const uint8_t* data, size_t size, uint64_t now);
    void on_connect(const Address& from, Reader& r, bool confirm, uint64_t now);
    void on_challenge(const Address& from, Reader& r, uint64_t now);
    void on_accept(const Address& from, Reader& r, uint64_t now);
    void on_refuse(const Address& from, Reader& r);
    void on_data(const Address& from, const uint8_t* packet, Reader& r, uint64_t now);
    void on_disconnect(const Address& from, const uint8_t* packet, Reader& r);
    void on_discover(const Address& from, Reader& r);
    void on_announce(const Address& from, Reader& r);

    void send_handshake(Peer& p, uint64_t now);
    void random_secret(uint8_t* out, size_t size);
    void new_keypair(crypto::KeyPair& k);
    void send_sealed(Peer& p, PacketKind kind, const uint8_t* plain, size_t size);
    std::vector<uint8_t> proof_text(const Peer& p, const uint8_t* host_key, const uint8_t* guest_pub, const uint8_t* host_pub,
                                    const std::vector<uint8_t>& guest_hello, const std::vector<uint8_t>& host_hello) const;
    Peer* open_sealed(const Address& from, const uint8_t* packet, Reader& r, std::vector<uint8_t>& plain);
    void send_refuse(const Address& to, uint64_t nonce, Reason reason, const std::string& detail);
    void flush(Peer& p, uint64_t now);
    void drop(PeerId id, Reason reason, const std::string& detail = {});
    Peer* find(const Address& a);
    uint64_t next_random();

    std::unique_ptr<Transport> transport_;
    EndpointConfig config_;
    std::string error_;
    uint8_t secret_[16] = {};
    crypto::KeyPair identity_{};         // listening: host_key() and its secret
    std::vector<uint8_t> hello_bytes_;   // config_.hello as it is sent
    uint64_t rng_ = 0;
    PeerId next_peer_ = 1;
    std::map<PeerId, std::unique_ptr<Peer>> peers_;
    std::unordered_map<Address, PeerId, AddressHash> by_address_;
    std::deque<Event> events_;
    std::vector<uint64_t> discover_nonces_;
    uint64_t rejected_ = 0;
};

}  // namespace rac::net
