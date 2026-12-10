#pragma once
// rac/net/relay.h - a relay for players who cannot reach each other directly (docs/online.md section 9.12): a host behind a
// NAT registers with a relay server anyone can run and gets a session code; guests join with the code; the relay forwards
// datagrams between them. The Endpoints above still do their own handshake and encryption end to end: the relay sees only
// sealed packets and who talks to whom.
//
//   host:   auto t = RelayTransport::host(UdpTransport::open(0, true), relay_address);   ... t->ready(), t->code()
//           Session::host(std::move(t), config)                                           (its Endpoint polls it)
//   guest:  auto t = RelayTransport::join(UdpTransport::open(0, true), relay_address, code);
//           poll it until ready() (or failed()), then Session::join(std::move(t), config, t_host_address, now)
//   server: RelayServer relay(UdpTransport::open(port, true), {});  each loop: relay.update(now)
//
// The wire (its own magic "RACR", little-endian):
//   REGISTER  (1)  host -> relay:  u64 nonce, padded to 256 bytes           (sent again every 5 s: the keepalive)
//   REGISTERED(2)  relay -> host:  u64 nonce, u32 code, u32 id
//   JOIN      (3)  guest -> relay: u64 nonce, u32 code, padded to 256 bytes  (again every 5 s)
//   JOINED    (4)  relay -> guest: u64 nonce, u32 id, u32 the host's id
//   NOJOIN    (5)  relay -> guest: u64 nonce                                  (no such code, or the session is full)
//   FORWARD   (6)  client -> relay: u32 to id, the datagram
//   DELIVER   (7)  relay -> client: u32 from id, the datagram
// A forward is delivered only between clients of the same session; a client not heard from for 30 s is forgotten (a host:
// with its session). Answers are smaller than the padded requests, and a forward is one datagram for one, so the relay
// amplifies nothing.
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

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
    uint32_t code() const { return code_; }  // the host's, once ready (to show the players)
    Address host_address() const { return Address::relay(host_id_); }

    void poll(uint64_t now_us) override;
    bool send(const Address& to, const uint8_t* data, size_t size) override;
    int receive(Address& from, uint8_t* buf, size_t capacity) override;
    Address local_address() const override { return ready() ? Address::relay(id_) : Address{}; }

private:
    enum class State { kStarting, kReady, kFailed };
    RelayTransport(std::unique_ptr<Transport> inner, const Address& relay, bool host, uint32_t code, uint64_t seed);
    void request();

    std::unique_ptr<Transport> inner_;
    Address relay_;
    bool host_;
    State state_ = State::kStarting;
    uint64_t nonce_ = 0;
    uint32_t code_ = 0, id_ = 0, host_id_ = 0;
    uint64_t started_ = 0, last_request_ = 0, last_answer_ = 0;
    bool timed_ = false;
};

struct RelayConfig {
    uint64_t expiry_us = 30'000'000;
    size_t max_sessions = 4096;
    size_t max_clients = 64;  // per session, the host included
    uint64_t seed = 0;        // 0: codes from the OS's random source
};

class RelayServer {
public:
    RelayServer(std::unique_ptr<Transport> transport, RelayConfig config);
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

    std::unique_ptr<Transport> transport_;
    RelayConfig config_;
    uint64_t rng_ = 0;
    uint32_t next_id_ = 1;
    std::unordered_map<Address, Client, AddressHash> clients_;        // by address
    std::unordered_map<uint32_t, Address> by_id_;
    std::map<uint32_t, std::vector<uint32_t>> sessions_;              // code -> ids (the host first)
    uint64_t forwarded_ = 0, rejected_ = 0;
};

}  // namespace rac::net
