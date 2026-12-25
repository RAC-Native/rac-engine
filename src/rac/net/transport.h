#pragma once
// rac/net/transport.h - where an Endpoint's datagrams go: the OS's UDP (UdpTransport) or a simulated network inside the
// process (LoopbackNetwork: latency, jitter, loss, duplicates and reordering, from a seed, on a clock the caller moves), so
// the protocol is tested without sockets and every test run is the same.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "address.h"

namespace rac::net {

inline constexpr size_t kMaxDatagramsAnUpdate = 4096;  // an endpoint's, a relay's: what is left waits for the next

class Transport {
public:
    virtual ~Transport() = default;
    // false when the datagram could not be handed to the network (it is then lost, as UDP's would be)
    virtual bool send(const Address& to, const uint8_t* data, size_t size) = 0;
    // one datagram into buf: its size, or -1 when none is waiting (never blocks)
    virtual int receive(Address& from, uint8_t* buf, size_t capacity) = 0;
    virtual Address local_address() const = 0;
    // where a peer really is, for a transport that gives its peers addresses of its own (relay.h); an empty one: not known (yet)
    virtual Address source(const Address& peer) const { return peer; }
    // called by the Endpoint at the start of each update (a transport with its own state to keep alive: relay.h)
    virtual void poll(uint64_t /*now_us*/) {}
    // for a transport with more than one way to a peer (relay.h): the way the last datagram to that address went, and the peer
    // acknowledged one that went that way. Only that proves a way: whoever sees the traffic can send on what it saw
    virtual uint32_t last_path(const Address& /*to*/) const { return 0; }
    virtual void arrived(const Address& /*to*/, uint32_t /*path*/) {}
};

// UDP over the OS (POSIX sockets, Winsock). Non-blocking; broadcast allowed (LAN discovery).
class UdpTransport final : public Transport {
public:
    ~UdpTransport() override;
    // port 0: any free port. ipv6: a dual-stack socket (IPv4 peers appear as IPv4 addresses). Null and a message on failure.
    static std::unique_ptr<UdpTransport> open(uint16_t port, bool ipv6, std::string* error = nullptr);
    // on 127.0.0.1 alone: only this machine reaches it, and Windows' firewall asks nothing (tests)
    static std::unique_ptr<UdpTransport> open_local(uint16_t port, std::string* error = nullptr);

    bool send(const Address& to, const uint8_t* data, size_t size) override;
    int receive(Address& from, uint8_t* buf, size_t capacity) override;
    Address local_address() const override { return local_; }

    // the IPv4 broadcast address of the local network (255.255.255.255) on port
    static Address broadcast(uint16_t port) { return Address::ipv4(255, 255, 255, 255, port); }
    // "1.2.3.4[:port]", "[::1][:port]", "name[:port]" (the OS's resolver: it may block for a moment); an empty Address and a
    // message when it is none of them
    static Address resolve(const std::string& text, uint16_t default_port, std::string* error = nullptr);

    // whether `from` is on this machine's home network: private and link-local addresses, a VPN's this machine is on
    // (100.64.0.0/10), this machine's own IPv6 network (/64). A public IPv4 address never is
    static bool at_home(const Address& from);
    // the same, `own` being this machine's address on the way there (an empty one: not known)
    static bool same_home(const Address& from, const Address& own);

private:
    UdpTransport() = default;
    static std::unique_ptr<UdpTransport> open_at(uint16_t port, bool ipv6, bool local, std::string* error);
    intptr_t socket_ = -1;
    bool ipv6_ = false;
    Address local_;
};

struct LinkConditions {
    uint64_t latency_us = 0;  // one way
    uint64_t jitter_us = 0;   // added, uniform in 0 .. jitter (reorders packets when larger than their spacing)
    double loss = 0;          // 0 .. 1
    double duplicate = 0;     // 0 .. 1: the packet is delivered twice (the copy with its own delay)
    // datagrams waiting at an endpoint, arrived and not yet received, beyond which new arrivals are dropped (an OS socket
    // buffer: about 100 datagrams of 1 KB at Linux's default 208 KB); 0: no limit
    size_t queue_limit = 0;
};

// A network of endpoints in one process. Every send is delivered (or lost) by the conditions and the seed; receive returns
// only what has arrived by the network's clock (set_time).
class LoopbackNetwork {
public:
    explicit LoopbackNetwork(uint64_t seed = 1);
    ~LoopbackNetwork();
    LoopbackNetwork(const LoopbackNetwork&) = delete;
    LoopbackNetwork& operator=(const LoopbackNetwork&) = delete;

    // a new endpoint's transport, at Address::loopback(n), n from 1; it must not outlive the network
    std::unique_ptr<Transport> create();
    void set_conditions(const LinkConditions& c) { conditions_ = c; }
    void set_time(uint64_t now_us) { now_ = now_us; }
    uint64_t sent() const { return sent_; }
    uint64_t dropped() const { return dropped_; }
    uint64_t overflowed() const { return overflowed_; }  // of those, dropped by a full queue (queue_limit)
    // the broadcast address: a datagram sent there reaches every other endpoint (not those behind a NAT)
    static Address broadcast() { return Address::loopback(0xffffffffu); }

    // An endpoint behind its own home router (docs/online.md 9.15's tests). Its transport's local address is private:
    // nothing outside reaches it. What it sends leaves from the NAT's public address, Address::loopback(public, port), with
    // a port the NAT maps; what comes back to that port gets in by the NAT's rule:
    //   kFullCone        anyone, once the mapping exists
    //   kRestricted      a host (any port) this endpoint has sent to
    //   kPortRestricted  an address (host and port) this endpoint has sent to
    //   kSymmetric       a new mapping (a new port) for each destination, and only that destination gets in
    enum class Nat { kFullCone, kRestricted, kPortRestricted, kSymmetric };
    std::unique_ptr<Transport> create_behind_nat(Nat type);
    // a port open for good on the router of the endpoint at `inside` (portmap.h's work): whoever sends there gets in, and is
    // answered from it. Its public address
    Address open_port(const Address& inside);
    uint64_t nat_dropped() const { return nat_dropped_; }  // datagrams a NAT kept out
    // no datagram between these two hosts (any port, both ways) while cut: a path that breaks
    void cut(const Address& a, const Address& b, bool cut);

private:
    friend class LoopbackTransport;
    struct Datagram {
        uint64_t at;
        uint64_t order;
        Address from;
        Address to;
        std::vector<uint8_t> data;
        bool queued = false;  // (arrived and kept in its endpoint's queue: queue_limit)
        bool lost = false;    // (arrived to a full queue)
    };
    void post(const Address& from, const Address& to, const uint8_t* data, size_t size);
    int take(const Address& to, Address& from, uint8_t* buf, size_t capacity);
    double uniform();

    LinkConditions conditions_;
    uint64_t rng_;
    uint64_t now_ = 0;
    uint64_t order_ = 0;
    uint64_t sent_ = 0;
    uint64_t dropped_ = 0;
    uint64_t overflowed_ = 0;
    uint32_t next_endpoint_ = 1;
    std::vector<uint32_t> endpoints_;
    std::vector<Datagram> in_flight_;
    struct Mapping {
        uint16_t port;
        Address dest;                   // kSymmetric: the one destination
        std::vector<Address> sent_to;   // every destination it was used for
    };
    struct Router {
        Nat type;
        uint32_t inside, outside;
        uint16_t next_port = 40000;
        std::vector<Mapping> mappings;
        uint16_t open_port = 0;
        std::vector<Address> through;   // who came in by it
    };
    std::vector<Router> routers_;
    std::vector<std::pair<uint32_t, uint32_t>> cuts_;
    uint64_t nat_dropped_ = 0;
};

}  // namespace rac::net
