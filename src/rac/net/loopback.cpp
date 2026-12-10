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

void LoopbackNetwork::post(const Address& from, const Address& to, const uint8_t* data, size_t size) {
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
