// rac::net's relay (relay.h): the client's transport and the server.
#include "relay.h"

#include <algorithm>
#include <cstring>

#include "crypto.h"
#include "wire.h"

namespace rac::net {

namespace {

enum : uint8_t { kRegister = 1, kRegistered = 2, kJoin = 3, kJoined = 4, kNoJoin = 5, kForward = 6, kDeliver = 7 };
constexpr size_t kRequestSize = 256;
constexpr size_t kMaxRelayed = 1400;  // a datagram the relay carries (an Endpoint's are 1,200 at most)
constexpr uint64_t kRetryUs = 250'000, kKeepaliveUs = 5'000'000, kGiveUpUs = 10'000'000, kSilentUs = 30'000'000;

uint64_t splitmix(uint64_t& s) {
    uint64_t z = (s += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

uint64_t random64(uint64_t& seed_state, bool seeded) {
    uint64_t v = 0;
    if (!seeded && crypto::random_bytes(&v, sizeof v)) return v;
    return splitmix(seed_state);
}

}  // namespace

// --- the client's transport ---

RelayTransport::RelayTransport(std::unique_ptr<Transport> inner, const Address& relay, bool host, uint32_t code, uint64_t seed)
    : inner_(std::move(inner)), relay_(relay), host_(host), code_(code) {
    uint64_t s = seed;
    nonce_ = random64(s, seed != 0);
}

std::unique_ptr<RelayTransport> RelayTransport::host(std::unique_ptr<Transport> inner, const Address& relay, uint64_t seed) {
    return std::unique_ptr<RelayTransport>(new RelayTransport(std::move(inner), relay, true, 0, seed));
}

std::unique_ptr<RelayTransport> RelayTransport::join(std::unique_ptr<Transport> inner, const Address& relay, uint32_t code,
                                                     uint64_t seed) {
    return std::unique_ptr<RelayTransport>(new RelayTransport(std::move(inner), relay, false, code, seed));
}

void RelayTransport::request() {
    std::vector<uint8_t> buf;
    Writer w(buf);
    w.u32(kRelayMagic);
    w.u8(host_ ? kRegister : kJoin);
    w.u64(nonce_);
    if (!host_) w.u32(code_);
    buf.resize(kRequestSize, 0);
    inner_->send(relay_, buf.data(), buf.size());
}

void RelayTransport::poll(uint64_t now) {
    if (!timed_) {
        timed_ = true;
        started_ = last_answer_ = now;
        last_request_ = now;
        request();
        return;
    }
    if (state_ == State::kFailed) return;
    if (state_ == State::kStarting) {
        // the answer is read here, so a guest can wait for ready() before its Session exists (nothing is delivered to a
        // client that is not ready: receive() returns nothing yet)
        Address from;
        uint8_t none[1];
        while (receive(from, none, sizeof none) >= 0) {}
        if (state_ != State::kStarting) return;
        if (now - started_ > kGiveUpUs) {
            state_ = State::kFailed;
            return;
        }
        if (now - last_request_ >= kRetryUs) {
            last_request_ = now;
            request();
        }
        return;
    }
    if (now - last_answer_ > kSilentUs) {
        state_ = State::kFailed;  // (the relay forgot us, or is gone)
        return;
    }
    if (now - last_request_ >= kKeepaliveUs) {
        last_request_ = now;
        request();
    }
}

bool RelayTransport::send(const Address& to, const uint8_t* data, size_t size) {
    if (!ready() || to.family != Address::Family::kRelay || size > kMaxRelayed) return false;
    std::vector<uint8_t> buf;
    Writer w(buf);
    w.u32(kRelayMagic);
    w.u8(kForward);
    w.u32(static_cast<uint32_t>(to.bytes[0] | (to.bytes[1] << 8) | (to.bytes[2] << 16) |
                                (static_cast<uint32_t>(to.bytes[3]) << 24)));
    w.bytes(data, size);
    return inner_->send(relay_, buf.data(), buf.size());
}

int RelayTransport::receive(Address& from, uint8_t* buf, size_t capacity) {
    uint8_t in[kMaxRelayed + 64];
    for (;;) {
        Address src;
        const int n = inner_->receive(src, in, sizeof in);
        if (n < 0) return -1;
        if (src != relay_) continue;  // (only the relay talks to a relayed client)
        Reader r(in, static_cast<size_t>(n));
        if (r.u32() != kRelayMagic) continue;
        const uint8_t kind = r.u8();
        if (kind == kDeliver) {
            const uint32_t id = r.u32();
            if (!r.ok() || !ready()) continue;
            last_answer_ = last_request_ > last_answer_ ? last_request_ : last_answer_;
            from = Address::relay(id);
            const size_t size = std::min(r.left(), capacity);
            if (size) std::memcpy(buf, r.cursor(), size);
            return static_cast<int>(size);
        }
        const uint64_t nonce = r.u64();
        if (!r.ok() || nonce != nonce_) continue;
        if (kind == kRegistered && host_) {
            code_ = r.u32();
            id_ = host_id_ = r.u32();
        } else if (kind == kJoined && !host_) {
            id_ = r.u32();
            host_id_ = r.u32();
        } else if (kind == kNoJoin && !host_) {
            state_ = State::kFailed;
            continue;
        } else {
            continue;
        }
        if (!r.ok()) continue;
        if (state_ == State::kStarting) state_ = State::kReady;
        last_answer_ = last_request_;  // (an answer to the last request: the relay still knows us)
    }
}

// --- the server ---

RelayServer::RelayServer(std::unique_ptr<Transport> transport, RelayConfig config)
    : transport_(std::move(transport)), config_(config), rng_(config.seed) {}

uint32_t RelayServer::new_code() {
    for (;;) {
        const uint32_t c = static_cast<uint32_t>(random64(rng_, config_.seed != 0));
        if (c != 0 && sessions_.find(c) == sessions_.end()) return c;
    }
}

void RelayServer::update(uint64_t now) {
    transport_->poll(now);
    uint8_t buf[kMaxRelayed + 64];
    Address from;
    int n;
    while ((n = transport_->receive(from, buf, sizeof buf)) >= 0) on_datagram(from, buf, static_cast<size_t>(n), now);
    // the silent are forgotten; a host's session with it
    std::vector<Address> gone;
    for (auto& [addr, c] : clients_)
        if (now - c.last_seen > config_.expiry_us) gone.push_back(addr);
    for (const Address& a : gone) {
        auto it = clients_.find(a);
        if (it == clients_.end()) continue;
        const Client c = it->second;
        clients_.erase(it);
        by_id_.erase(c.id);
        auto s = sessions_.find(c.code);
        if (s == sessions_.end()) continue;
        if (c.is_host) {
            for (uint32_t id : s->second) {
                auto b = by_id_.find(id);
                if (b == by_id_.end()) continue;
                clients_.erase(b->second);
                by_id_.erase(b);
            }
            sessions_.erase(s);
        } else {
            s->second.erase(std::remove(s->second.begin(), s->second.end(), c.id), s->second.end());
        }
    }
}

void RelayServer::on_datagram(const Address& from, const uint8_t* data, size_t size, uint64_t now) {
    Reader r(data, size);
    if (r.u32() != kRelayMagic || !r.ok()) {
        ++rejected_;
        return;
    }
    const uint8_t kind = r.u8();
    auto reply = [&](uint8_t k, uint64_t nonce, std::initializer_list<uint32_t> words) {
        std::vector<uint8_t> out;
        Writer w(out);
        w.u32(kRelayMagic);
        w.u8(k);
        w.u64(nonce);
        for (uint32_t v : words) w.u32(v);
        transport_->send(from, out.data(), out.size());
    };
    if (kind == kForward) {
        const uint32_t to = r.u32();
        auto me = clients_.find(from);
        auto dest = by_id_.find(to);
        if (!r.ok() || me == clients_.end() || dest == by_id_.end() || r.left() > kMaxRelayed) {
            ++rejected_;
            return;
        }
        const Client& target = clients_.at(dest->second);
        if (target.code != me->second.code || target.id == me->second.id) {
            ++rejected_;
            return;
        }
        me->second.last_seen = now;
        std::vector<uint8_t> out;
        Writer w(out);
        w.u32(kRelayMagic);
        w.u8(kDeliver);
        w.u32(me->second.id);
        w.bytes(r.cursor(), r.left());
        transport_->send(target.address, out.data(), out.size());
        ++forwarded_;
        return;
    }
    if (kind != kRegister && kind != kJoin) {
        ++rejected_;
        return;
    }
    const uint64_t nonce = r.u64();
    const uint32_t code = kind == kJoin ? r.u32() : 0;
    if (!r.ok() || size < kRequestSize) {  // (unpadded: no answer)
        ++rejected_;
        return;
    }
    auto known = clients_.find(from);
    if (known != clients_.end() && known->second.nonce == nonce) {  // a keepalive, or our answer was lost
        Client& c = known->second;
        c.last_seen = now;
        if (c.is_host)
            reply(kRegistered, nonce, {c.code, c.id});
        else
            reply(kJoined, nonce, {c.id, sessions_.at(c.code).front()});
        return;
    }
    if (known != clients_.end()) {  // (the same address, a new nonce: a fresh start; the old entry goes at its expiry)
        ++rejected_;
        return;
    }
    Client c;
    c.address = from;
    c.nonce = nonce;
    c.last_seen = now;
    c.id = next_id_++;
    if (kind == kRegister) {
        if (sessions_.size() >= config_.max_sessions) {
            ++rejected_;
            return;
        }
        c.is_host = true;
        c.code = new_code();
        sessions_[c.code] = {c.id};
        reply(kRegistered, nonce, {c.code, c.id});
    } else {
        auto s = sessions_.find(code);
        if (s == sessions_.end() || s->second.size() >= config_.max_clients) {
            reply(kNoJoin, nonce, {});
            return;
        }
        c.code = code;
        s->second.push_back(c.id);
        reply(kJoined, nonce, {c.id, s->second.front()});
    }
    by_id_[c.id] = from;
    clients_[from] = c;
}

}  // namespace rac::net
