// The simulated network of transport.h, for tests and for running a session's peers in one process.
#include <algorithm>
#include <cstring>

#include "transport.h"

namespace rac::net {

class LoopbackTransport final : public Transport {
public:
    LoopbackTransport(LoopbackNetwork& net, Address self) : net_(net), self_(self) {}
    bool send(const Address& to, const uint8_t* data, size_t size) override {
        net_.post(self_, to, data, size);
        return true;
    }
    int receive(Address& from, uint8_t* buf, size_t capacity) override { return net_.take(self_, from, buf, capacity); }
    Address local_address() const override { return self_; }

private:
    LoopbackNetwork& net_;
    Address self_;
};

LoopbackNetwork::LoopbackNetwork(uint64_t seed) : rng_(seed ? seed : 1) {}
LoopbackNetwork::~LoopbackNetwork() = default;

std::unique_ptr<Transport> LoopbackNetwork::create() {
    const uint32_t n = next_endpoint_++;
    endpoints_.push_back(n);
    return std::make_unique<LoopbackTransport>(*this, Address::loopback(n));
}

double LoopbackNetwork::uniform() {
    // splitmix64: a fixed sequence per seed
    uint64_t z = (rng_ += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    z ^= z >> 31;
    return static_cast<double>(z >> 11) * (1.0 / 9007199254740992.0);
}

std::unique_ptr<Transport> LoopbackNetwork::create_behind_nat(Nat type) {
    Router r;
    r.type = type;
    r.inside = next_endpoint_++;
    r.outside = next_endpoint_++;
    routers_.push_back(r);
    return std::make_unique<LoopbackTransport>(*this, Address::loopback(r.inside));
}

namespace {
uint32_t host_number(const Address& a) {
    return a.bytes[0] | (a.bytes[1] << 8) | (a.bytes[2] << 16) | (static_cast<uint32_t>(a.bytes[3]) << 24);
}
}  // namespace

Address LoopbackNetwork::open_port(const Address& inside) {
    for (Router& r : routers_) {
        if (r.inside != host_number(inside)) continue;
        r.open_port = 47100;
        return Address::loopback(r.outside, r.open_port);
    }
    return {};
}

void LoopbackNetwork::cut(const Address& a, const Address& b, bool on) {
    const std::pair<uint32_t, uint32_t> k{std::min(host_number(a), host_number(b)), std::max(host_number(a), host_number(b))};
    cuts_.erase(std::remove(cuts_.begin(), cuts_.end(), k), cuts_.end());
    if (on) cuts_.push_back(k);
}

void LoopbackNetwork::post(const Address& from_in, const Address& to_in, const uint8_t* data, size_t size) {
    Address from = from_in, to = to_in;
    const bool routed = to.family == Address::Family::kLoopback && !routers_.empty();
    // leaving through the sender's router: a mapping, the public source
    for (Router& r : routers_) {
        if (!routed) break;
        if (from.family != Address::Family::kLoopback || host_number(from) != r.inside) continue;
        if (to == broadcast()) return;  // (another network's broadcast does not cross the router)
        if (std::find(r.through.begin(), r.through.end(), to) != r.through.end()) {
            from = Address::loopback(r.outside, r.open_port);
            break;
        }
        Mapping* m = nullptr;
        for (Mapping& x : r.mappings)
            if (r.type != Nat::kSymmetric || x.dest == to) m = &x;
        if (!m) {
            r.mappings.push_back({r.next_port++, to, {}});
            m = &r.mappings.back();
        }
        if (std::find(m->sent_to.begin(), m->sent_to.end(), to) == m->sent_to.end()) m->sent_to.push_back(to);
        from = Address::loopback(r.outside, m->port);
        break;
    }
    if (!cuts_.empty()) {
        const std::pair<uint32_t, uint32_t> k{std::min(host_number(from), host_number(to)),
                                              std::max(host_number(from), host_number(to))};
        if (std::find(cuts_.begin(), cuts_.end(), k) != cuts_.end()) {
            ++dropped_;
            return;
        }
    }
    // arriving at a router: its rule, then the endpoint inside; a private address is out of reach
    for (Router& r : routers_) {
        if (!routed) break;
        if (host_number(to) == r.inside) {
            ++nat_dropped_;
            return;
        }
        if (host_number(to) != r.outside) continue;
        if (r.open_port != 0 && to.port == r.open_port) {
            if (std::find(r.through.begin(), r.through.end(), from) == r.through.end()) r.through.push_back(from);
            to = Address::loopback(r.inside);
            break;
        }
        const Mapping* m = nullptr;
        for (const Mapping& x : r.mappings)
            if (x.port == to.port) m = &x;
        bool in = m != nullptr;
        if (in && r.type == Nat::kRestricted)
            in = std::any_of(m->sent_to.begin(), m->sent_to.end(), [&](const Address& a) { return host_number(a) == host_number(from); });
        if (in && r.type == Nat::kPortRestricted)
            in = std::find(m->sent_to.begin(), m->sent_to.end(), from) != m->sent_to.end();
        if (in && r.type == Nat::kSymmetric) in = m->dest == from;
        if (!in) {
            ++nat_dropped_;
            return;
        }
        to = Address::loopback(r.inside);
        break;
    }
    std::vector<Address> targets;
    if (to == broadcast()) {
        for (uint32_t n : endpoints_)
            if (Address::loopback(n) != from) targets.push_back(Address::loopback(n));
    } else {
        targets.push_back(to);
    }
    for (const Address& t : targets) {
        ++sent_;
        if (uniform() < conditions_.loss) {
            ++dropped_;
            continue;
        }
        const int copies = uniform() < conditions_.duplicate ? 2 : 1;
        for (int i = 0; i < copies; ++i) {
            Datagram d;
            d.at = now_ + conditions_.latency_us +
                   static_cast<uint64_t>(uniform() * static_cast<double>(conditions_.jitter_us));
            d.order = order_++;
            d.from = from;
            d.to = t;
            d.data.assign(data, data + size);
            in_flight_.push_back(std::move(d));
        }
    }
}

int LoopbackNetwork::take(const Address& to, Address& from, uint8_t* buf, size_t capacity) {
    if (conditions_.queue_limit != 0) {
        // the arrivals since the endpoint last received, in arrival order, kept while its queue has room: the rest dropped
        // (the endpoint does not receive between them, so its queue only grows meanwhile)
        size_t queued = 0;
        std::vector<Datagram*> arrived;
        for (Datagram& d : in_flight_) {
            if (d.to != to || d.at > now_) continue;
            if (d.queued) ++queued;
            else arrived.push_back(&d);
        }
        std::sort(arrived.begin(), arrived.end(),
                  [](const Datagram* a, const Datagram* b) { return a->at != b->at ? a->at < b->at : a->order < b->order; });
        for (Datagram* d : arrived) {
            if (queued < conditions_.queue_limit) {
                d->queued = true;
                ++queued;
            } else {
                d->lost = true;  // (erased below)
                ++dropped_;
                ++overflowed_;
            }
        }
        in_flight_.erase(std::remove_if(in_flight_.begin(), in_flight_.end(), [](const Datagram& d) { return d.lost; }),
                         in_flight_.end());
    }
    auto best = in_flight_.end();
    for (auto it = in_flight_.begin(); it != in_flight_.end(); ++it) {
        if (it->to != to || it->at > now_) continue;
        if (best == in_flight_.end() || it->at < best->at || (it->at == best->at && it->order < best->order)) best = it;
    }
    if (best == in_flight_.end()) return -1;
    from = best->from;
    const size_t n = std::min(capacity, best->data.size());  // (a datagram larger than the buffer is cut, as UDP's)
    if (n) std::memcpy(buf, best->data.data(), n);
    in_flight_.erase(best);
    return static_cast<int>(n);
}

}  // namespace rac::net
