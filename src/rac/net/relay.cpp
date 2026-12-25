// rac::net's relay (relay.h): the client's transport and the server.
#include "relay.h"

#include <algorithm>
#include <cstring>

#include "crypto.h"
#include "protocol.h"
#include "wire.h"

namespace rac::net {

namespace {

enum : uint8_t {
    kRegister = 1, kRegistered = 2, kJoin = 3, kJoined = 4, kNoJoin = 5, kForward = 6, kDeliver = 7,
    kPeerInfo = 8, kPeer = 9, kProbe = 10, kProbeAck = 11, kDirect = 12, kChallenge = 13, kCandidates = 14,
};
constexpr size_t kRequestSize = 256;
constexpr uint64_t kCookieBucketUs = 10'000'000, kMinuteUs = 60'000'000;
constexpr uint64_t kForgetUs = 60'000'000;  // a peer nothing came from
constexpr uint64_t kReopenAfterUs = 1'000'000;  // a client silent this long may be replaced by a new one at its address
constexpr size_t kMaxRelayed = 1400;  // a datagram the relay carries (an Endpoint's are 1,200 at most)
constexpr uint64_t kRetryUs = 250'000, kKeepaliveUs = 5'000'000, kGiveUpUs = 10'000'000, kSilentUs = 30'000'000;
// punching: probes every 100 ms for 2 s, again after 30 s if no path; a direct path probed every second, and given up
// (back to the relay) after 3 s in which nothing sent on it was acknowledged
constexpr uint64_t kProbeEveryUs = 100'000, kProbeWindowUs = 2'000'000, kProbeAgainUs = 30'000'000;
constexpr uint32_t kTryEvery = 4;  // until a direct path is proven, one datagram in this many goes there
constexpr uint64_t kDirectKeepaliveUs = 1'000'000, kDirectSilentUs = 3'000'000, kAskAgainUs = 1'000'000;
constexpr uint64_t kTellEveryUs = 500'000;  // in a probing window
constexpr size_t kMaxDropped = 2'000;
constexpr size_t kMaxCandidates = 4, kMaxHeard = 4;
constexpr int kMaxCandidateChanges = 8;

void write_address(Writer& w, const Address& a) {
    w.u8(static_cast<uint8_t>(a.family));
    w.bytes(a.bytes, sizeof a.bytes);
    w.u16(a.port);
}

Address read_address(Reader& r) {
    Address a;
    a.family = static_cast<Address::Family>(r.u8());
    const uint8_t* b = r.take(sizeof a.bytes);
    if (b) std::memcpy(a.bytes, b, sizeof a.bytes);
    a.port = r.u16();
    return a;
}

uint32_t relay_id(const Address& a) {
    return static_cast<uint32_t>(a.bytes[0] | (a.bytes[1] << 8) | (a.bytes[2] << 16) | (static_cast<uint32_t>(a.bytes[3]) << 24));
}

uint64_t splitmix(uint64_t& s) {
    uint64_t z = (s += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

// false: the OS's random source failed
bool random64(uint64_t& seed_state, bool seeded, uint64_t& v) {
    if (!seeded) return crypto::random_bytes(&v, sizeof v);
    v = splitmix(seed_state);
    return true;
}

}  // namespace

// --- the client's transport ---

RelayTransport::RelayTransport(std::unique_ptr<Transport> inner, const Address& relay, bool host, uint32_t code, uint64_t seed)
    : inner_(std::move(inner)), relay_(relay), host_(host), code_(code) {
    uint64_t s = seed;
    if (!random64(s, seed != 0, nonce_)) state_ = State::kFailed;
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
    w.u64(cookie_bucket_);
    w.u64(cookie_);
    buf.resize(kRequestSize, 0);
    inner_->send(relay_, buf.data(), buf.size());
}

void RelayTransport::poll(uint64_t now) {
    now_ = now;
    dropped_ = 0;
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
    if (punching_) punch(now);
}

void RelayTransport::ask(uint32_t peer) {
    Peer& p = peers_[peer];
    p.asked = now_ ? now_ : 1;
    std::vector<uint8_t> buf;
    Writer w(buf);
    w.u32(kRelayMagic);
    w.u8(kPeerInfo);
    w.u32(peer);
    buf.resize(kRequestSize, 0);
    inner_->send(relay_, buf.data(), buf.size());
}

void RelayTransport::probe(uint32_t peer, Peer& p, uint8_t kind, const Address& to) {
    std::vector<uint8_t> buf;
    Writer w(buf);
    w.u32(kRelayMagic);
    w.u8(kind);
    w.u32(id_);
    w.u32(peer);
    w.u64(p.token);
    inner_->send(to, buf.data(), buf.size());
    if (kind == kProbe) p.last_probe = now_;
}

bool RelayTransport::knows(const Peer& p, const Address& a) const {
    return a == p.address || std::find(p.candidates.begin(), p.candidates.end(), a) != p.candidates.end() ||
           std::find(p.seen.begin(), p.seen.end(), a) != p.seen.end();
}

void RelayTransport::tell(uint32_t id, Peer& p) {
    p.told = now_;
    std::vector<uint8_t> buf;
    Writer w(buf);
    w.u32(kRelayMagic);
    w.u8(kForward);
    w.u32(id);
    w.u32(kRelayMagic);
    w.u8(kCandidates);
    w.u64(p.token);
    w.u8(1);
    write_address(w, open_port_);
    inner_->send(relay_, buf.data(), buf.size());
}

void RelayTransport::on_candidates(Peer& p, const uint8_t* data, size_t size) {
    Reader r(data, size);
    r.skip(5);  // (magic, kind)
    if (r.u64() != p.token || !p.info || !r.ok()) return;
    std::vector<Address> found;
    for (int n = r.u8(); n > 0 && found.size() < kMaxCandidates; --n) {
        const Address a = read_address(r);
        if (!r.ok()) return;
        // (public addresses only: a peer does not get to choose what is probed inside this player's home. A kind of address
        // this build does not know is a later build's)
        const bool simulated = a.family == Address::Family::kLoopback && inner_->local_address().family == a.family;
        // (and the peer's own: a router's open port has the address the relay sees it by, so nobody else is probed. Seen by
        // IPv6, or by a private address, at home with the relay, there is nothing to compare)
        const bool its_own = !(p.reported.is_public() || simulated) || std::memcmp(a.bytes, p.reported.bytes, sizeof a.bytes) == 0;
        if ((a.is_public() || simulated) && its_own && a.port != 0) found.push_back(a);
    }
    if (found.empty() || found == p.candidates || p.changes >= kMaxCandidateChanges) return;
    ++p.changes;
    p.candidates = std::move(found);
    if (p.direct) return;
    p.probing_since = now_;
    p.last_probe = 0;
    p.window_said = false;
}

void RelayTransport::set_port_mapping(std::function<std::unique_ptr<PortMapper>()> open) {
    open_mapper_ = std::move(open);
    if (open_mapper_) return;
    mapper_.reset();
    open_port_ = {};
    mapping_said_.clear();
}

bool RelayTransport::stranger(const Address& from) const {
    if (!guarded_ || strangers_ || from.family == Address::Family::kIpv6) return false;  // (the open port is IPv4's)
    const bool home = from.is_private() || (from.family == Address::Family::kIpv4 && from.bytes[0] == 127);
    // (some routers put their own address on what comes in by an open port)
    return !home || (from.family == router_.family && std::memcmp(from.bytes, router_.bytes, sizeof from.bytes) == 0);
}

void RelayTransport::update_mapping(uint64_t now) {
    if (!mapper_) {
        if (!open_mapper_ || !(host_ || map_wanted_)) return;
        guarded_ = true;
        mapper_ = open_mapper_();
        open_mapper_ = nullptr;
        if (!mapper_) return;
    }
    PortMapResult r = mapper_->result();
    mapping_said_ = std::move(r.detail);
    const Address at = r.state == PortMapResult::State::kOpen ? r.external : Address{};
    if (r.router.valid()) router_ = r.router;
    if (at == open_port_) return;
    open_port_ = at;
    if (!at.valid()) return;
    for (auto& [id, p] : peers_) {
        if (!p.info || p.direct) continue;
        p.told = 0;
        p.probing_since = now;
        p.last_probe = 0;
        p.window_said = false;
    }
}

void RelayTransport::report(uint32_t id, Peer& p, bool direct) {
    std::string why;
    if (direct) {
        const bool theirs = p.address != p.reported && std::find(p.candidates.begin(), p.candidates.end(), p.address) != p.candidates.end();
        why = theirs ? "to the port open on the other player's router" : open_port_.valid() ? "hole punching or this router's open port" : "hole punching";
    } else {
        why = "no direct way found";
    }
    why += "; this router: ";
    if (open_port_.valid()) why += "port open (" + mapping_said_ + ")";
    else if (mapper_) why += mapping_said_.empty() ? "still asking it" : "port not opened (" + mapping_said_ + ")";
    else why += "not asked";
    why += p.candidates.empty() ? "; the other player's: nothing said" : "; the other player's: port open";
    std::string all = (direct ? "d" : "r") + why;
    if (all == p.said) return;
    p.said = std::move(all);
    if (reports_.size() < 64) reports_.push_back({Address::relay(id), direct, std::move(why)});
}

bool RelayTransport::poll_path(PathReport& out) {
    if (reports_.empty()) return false;
    out = std::move(reports_.front());
    reports_.pop_front();
    return true;
}

void RelayTransport::punch(uint64_t now) {
    update_mapping(now);
    // (a client that comes back has a new number: the old one is forgotten. One only silent is met anew at its next datagram)
    for (auto it = peers_.begin(); it != peers_.end();) {
        if (it->second.heard == 0) it->second.heard = now;
        it = now - it->second.heard > kForgetUs ? peers_.erase(it) : std::next(it);
    }
    for (auto& [id, p] : peers_) {
        if (!p.info) {
            if (p.asked && now - p.asked >= kAskAgainUs) ask(id);
            continue;
        }
        if (p.direct) {
            if (now - p.last_arrived > kDirectSilentUs) {  // (the path broke: the relay again, and a new try)
                fallbacks_ += p.proven;
                p.rest_until = now + kProbeAgainUs;
                p.direct = p.proven = false;
                p.probing_since = now;
                p.last_probe = 0;
                p.window_said = false;
            } else if (now - p.last_probe >= kDirectKeepaliveUs) {
                probe(id, p, kProbe, p.address);
            }
            continue;
        }
        if (now - p.probing_since >= kProbeAgainUs) p.probing_since = now, p.window_said = false;
        if (now - p.probing_since >= kProbeWindowUs) {
            map_wanted_ = true;
            // (said once the router's answer is known too)
            if (!p.window_said && !open_mapper_ && (!mapper_ || mapper_->result().state != PortMapResult::State::kSearching)) {
                p.window_said = true;
                report(id, p, false);
            }
            continue;
        }
        if (open_port_.valid() && (p.told == 0 || now - p.told >= kTellEveryUs)) tell(id, p);
        if (now - p.last_probe < kProbeEveryUs) continue;
        probe(id, p, kProbe, p.address);
        if (p.candidates.empty()) continue;
        for (const Address& a : p.candidates)
            if (a != p.address) probe(id, p, kProbe, a);
        // (the peer's probes from its open port do not hide where the relay saw it)
        if (p.reported != p.address) probe(id, p, kProbe, p.reported);
    }
}

bool RelayTransport::direct(const Address& peer) const {
    auto it = peers_.find(relay_id(peer));
    return peer.family == Address::Family::kRelay && it != peers_.end() && it->second.proven;
}

uint32_t RelayTransport::last_path(const Address& to) const {
    auto it = peers_.find(relay_id(to));
    return to.family == Address::Family::kRelay && it != peers_.end() ? it->second.last_path : 0;
}

void RelayTransport::arrived(const Address& to, uint32_t path) {
    auto it = peers_.find(relay_id(to));
    if (path == 0 || to.family != Address::Family::kRelay || it == peers_.end()) return;
    Peer& p = it->second;
    if (!p.direct || path != p.path) return;  // (an earlier try's)
    p.last_arrived = now_;
    if (p.proven) return;
    p.proven = true;
    report(relay_id(to), p, true);
}

size_t RelayTransport::direct_peers() const {
    size_t n = 0;
    for (auto& [id, p] : peers_) n += p.proven;
    return n;
}

Address RelayTransport::peer_public_address(const Address& peer) const {
    auto it = peers_.find(relay_id(peer));
    return it == peers_.end() || !it->second.info ? Address{} : it->second.address;
}

Address RelayTransport::source(const Address& peer) const {
    if (peer.family != Address::Family::kRelay) return peer;
    // (the relay's word, not where its probes come from: a peer chooses that)
    const auto it = peers_.find(relay_id(peer));
    return it == peers_.end() || !it->second.info ? Address{} : it->second.reported;
}

bool RelayTransport::send(const Address& to, const uint8_t* data, size_t size) {
    if (to.family != Address::Family::kRelay) return inner_->send(to, data, size);  // (a direct address: past the relay)
    if (!ready() || to.family != Address::Family::kRelay || size > kMaxRelayed) return false;
    const uint32_t id = relay_id(to);
    std::vector<uint8_t> buf;
    Writer w(buf);
    w.u32(kRelayMagic);
    if (punching_) {
        Peer& p = peers_[id];
        if (!p.info && !p.asked) ask(id);
        p.last_path = p.proven || (p.direct && p.sent++ % kTryEvery == 0) ? p.path : 0;
        if (p.last_path != 0) {
            w.u8(kDirect);
            w.u32(id_);
            w.bytes(data, size);
            return inner_->send(p.address, buf.data(), buf.size());
        }
    }
    w.u8(kForward);
    w.u32(id);
    w.bytes(data, size);
    return inner_->send(relay_, buf.data(), buf.size());
}

int RelayTransport::receive(Address& from, uint8_t* buf, size_t capacity) {
    uint8_t in[kMaxRelayed + 64];
    // (a flood of datagrams nobody here wants: the rest of them at the next poll, not all in one frame)
    for (; dropped_ < kMaxDropped; ++dropped_) {
        Address src;
        const int n = inner_->receive(src, in, sizeof in);
        if (n < 0) return -1;
        Reader r(in, static_cast<size_t>(n));
        const bool relay_wire = r.u32() == kRelayMagic && r.ok();
        if (!relay_wire) {
            if (src == relay_ || stranger(src)) continue;
            // anyone else's own datagram (a LAN player reaching a relayed host directly, its discovery): as it came. A
            // rac::net packet starts with its own magic, "RACN", never "RACR".
            from = src;
            const size_t size = std::min(static_cast<size_t>(n), capacity);
            if (size) std::memcpy(buf, in, size);
            return static_cast<int>(size);
        }
        const uint8_t kind = r.u8();
        if (src != relay_) {  // a peer, directly: probes and direct datagrams only
            if (!ready() || !punching_) continue;
            const uint32_t peer = r.u32();
            auto it = peers_.find(peer);
            if (!r.ok() || it == peers_.end() || !it->second.info) continue;
            Peer& p = it->second;
            if (kind == kDirect) {
                if (!knows(p, src)) continue;
                p.heard = now_;
                from = Address::relay(peer);
                const size_t size = std::min(r.left(), capacity);
                if (size) std::memcpy(buf, r.cursor(), size);
                return static_cast<int>(size);
            }
            const uint32_t to = r.u32();
            const uint64_t token = r.u64();
            if ((kind != kProbe && kind != kProbeAck) || !r.ok() || to != id_ || token != p.token) continue;
            p.heard = now_;
            if (p.direct) {  // (a keepalive; a path in use stays where it is)
                if (kind == kProbe && knows(p, src)) probe(peer, p, kProbeAck, src);
                continue;
            }
            if (now_ < p.rest_until) continue;
            if (std::find(p.seen.begin(), p.seen.end(), src) == p.seen.end()) {
                if (p.seen.size() >= kMaxHeard) p.seen.erase(p.seen.begin());
                p.seen.push_back(src);
            }
            p.address = src;  // (where it really comes from: right even when its NAT gave us another port to send to)
            if (kind == kProbeAck) {
                p.direct = true;
                p.sent = 0;
                ++p.path;
                p.last_arrived = now_;  // (from here it has 3 s to prove itself)
                continue;
            }
            probe(peer, p, kProbeAck, src);
            if (now_ - p.probing_since >= kProbeWindowUs) p.probing_since = now_, p.window_said = false;  // (it tries now: so does this side)
            continue;
        }
        if (kind == kDeliver) {
            const uint32_t id = r.u32();
            if (!r.ok() || !ready()) continue;
            last_answer_ = last_request_ > last_answer_ ? last_request_ : last_answer_;
            if (punching_) {
                Peer& p = peers_[id];
                p.heard = now_;
                if (!p.info && !p.asked) ask(id);
                Reader inside(r.cursor(), r.left());
                if (inside.u32() == kRelayMagic && inside.u8() == kCandidates && inside.ok()) {
                    on_candidates(p, r.cursor(), r.left());
                    continue;
                }
            }
            from = Address::relay(id);
            const size_t size = std::min(r.left(), capacity);
            if (size) std::memcpy(buf, r.cursor(), size);
            return static_cast<int>(size);
        }
        if (kind == kPeer) {
            const uint32_t id = r.u32();
            const Address at = read_address(r);
            const uint64_t token = r.u64();
            if (!r.ok() || !ready() || id == id_) continue;
            Peer& p = peers_[id];
            if (p.info && p.direct) continue;  // (a path already works)
            p.info = true;
            p.address = p.reported = at;
            p.token = token;
            p.probing_since = now_;
            p.last_probe = 0;
            continue;
        }
        const uint64_t nonce = r.u64();
        if (!r.ok() || nonce != nonce_) continue;
        if (kind == kChallenge) {
            const uint64_t bucket = r.u64(), cookie = r.u64();
            if (!r.ok() || state_ == State::kFailed || cookie == cookie_) continue;  // (the same again: the next retry)
            cookie_bucket_ = bucket;
            cookie_ = cookie;
            request();
            continue;
        }
        if (kind == kRegistered && host_) {
            code_ = r.u32();
            id_ = host_id_ = r.u32();
        } else if (kind == kJoined && !host_) {
            id_ = r.u32();
            host_id_ = r.u32();
        } else if (kind == kNoJoin && !host_) {
            state_ = State::kFailed;
            refused_ = true;
            continue;
        } else {
            continue;
        }
        if (!r.ok()) continue;
        if (state_ == State::kStarting) state_ = State::kReady;
        last_answer_ = last_request_;  // (an answer to the last request: the relay still knows us)
    }
    return -1;
}

// --- the server ---

RelayServer::RelayServer(std::unique_ptr<Transport> transport, RelayConfig config)
    : transport_(std::move(transport)), config_(config), rng_(config.seed) {
    for (size_t i = 0; i < sizeof secret_; i += 8) {
        uint64_t v = 0;
        valid_ = random64(rng_, config_.seed != 0, v) && valid_;
        std::memcpy(secret_ + i, &v, 8);
    }
}

void RelayServer::forget(uint32_t id) {
    const auto at = by_id_.find(id);
    if (at == by_id_.end()) return;
    const auto source = per_source_.find(at->second.network());
    if (source != per_source_.end() && --source->second == 0) per_source_.erase(source);
    clients_.erase(at->second);
    by_id_.erase(at);
}

uint32_t RelayServer::new_code() {
    for (;;) {
        uint64_t v = 0;
        valid_ = random64(rng_, config_.seed != 0, v) && valid_;
        if (!valid_) return 0;
        const uint32_t c = static_cast<uint32_t>(v);
        if (c != 0 && sessions_.find(c) == sessions_.end()) return c;
    }
}

void RelayServer::update(uint64_t now) {
    if (!valid_) return;
    if (now - wrong_codes_since_ >= kMinuteUs) {
        wrong_codes_since_ = now;
        wrong_codes_.clear();
    }
    transport_->poll(now);
    uint8_t buf[kMaxRelayed + 64];
    Address from;
    int n;
    // (what is left waits for the next update)
    for (size_t taken = 0; taken < kMaxDatagramsAnUpdate && (n = transport_->receive(from, buf, sizeof buf)) >= 0; ++taken)
        on_datagram(from, buf, static_cast<size_t>(n), now);
    // the silent are forgotten; a host's session with it
    std::vector<Address> gone;
    for (auto& [addr, c] : clients_)
        if (now - c.last_seen > config_.expiry_us) gone.push_back(addr);
    for (const Address& a : gone) remove(a);
}

// the client at `a` gone, a host's whole session with it
void RelayServer::remove(const Address& a) {
    auto it = clients_.find(a);
    if (it == clients_.end()) return;
    const Client c = it->second;
    forget(c.id);
    auto s = sessions_.find(c.code);
    if (s == sessions_.end()) return;
    if (c.is_host) {
        const std::vector<uint32_t> ids = s->second;
        sessions_.erase(s);
        for (uint32_t id : ids) forget(id);
    } else {
        s->second.erase(std::remove(s->second.begin(), s->second.end(), c.id), s->second.end());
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
    if (kind == kPeerInfo) {
        const uint32_t to = r.u32();
        auto me = clients_.find(from);
        auto dest = by_id_.find(to);
        if (!r.ok() || size < kRequestSize || me == clients_.end() || dest == by_id_.end()) {
            ++rejected_;
            return;
        }
        const Client& a = me->second;
        const Client& b = clients_.at(dest->second);
        if (a.code != b.code || a.id == b.id) {
            ++rejected_;
            return;
        }
        uint8_t key[12];
        const uint32_t lo = std::min(a.id, b.id), hi = std::max(a.id, b.id);
        std::memcpy(key, &a.code, 4);
        std::memcpy(key + 4, &lo, 4);
        std::memcpy(key + 8, &hi, 4);
        const uint64_t token = siphash24(secret_, key, sizeof key);
        auto introduce = [&](const Client& to_client, const Client& other) {  // (two small answers to a 256-byte request)
            std::vector<uint8_t> out;
            Writer w(out);
            w.u32(kRelayMagic);
            w.u8(kPeer);
            w.u32(other.id);
            write_address(w, other.address);
            w.u64(token);
            transport_->send(to_client.address, out.data(), out.size());
        };
        introduce(a, b);
        introduce(b, a);
        return;
    }
    if (kind != kRegister && kind != kJoin) {
        ++rejected_;
        return;
    }
    const uint64_t nonce = r.u64();
    const uint32_t code = kind == kJoin ? r.u32() : 0;
    const uint64_t bucket = r.u64(), cookie = r.u64();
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
    // (a client in use is not replaced: the new nonce may be an old game's datagram come late, or an onlooker's)
    if (known != clients_.end() && now - known->second.last_seen < kReopenAfterUs) {
        ++rejected_;
        return;
    }
    // a new address, or a known one with a new nonce (a game closed and opened again on its port), proves that it gets our
    // answers before anything is kept for it (as the Endpoint's handshake)
    const uint64_t current = now / kCookieBucketUs;
    if ((bucket != current && bucket + 1 != current) || cookie != handshake_cookie(secret_, from, nonce, bucket)) {
        std::vector<uint8_t> out;
        Writer w(out);
        w.u32(kRelayMagic);
        w.u8(kChallenge);
        w.u64(nonce);
        w.u64(current);
        w.u64(handshake_cookie(secret_, from, nonce, current));
        transport_->send(from, out.data(), out.size());
        return;
    }
    remove(from);  // (proven: the old game at this address is no more)
    if (config_.max_per_source) {
        const auto source = per_source_.find(from.network());
        if (source != per_source_.end() && source->second >= config_.max_per_source) {
            ++rejected_;
            return;
        }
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
        if (!valid_) return;
        sessions_[c.code] = {c.id};
        reply(kRegistered, nonce, {c.code, c.id});
    } else {
        // (not answered, a right code either: the answers would tell which codes exist)
        if (config_.max_wrong_codes) {
            const auto wrong = wrong_codes_.find(from.network());
            if (wrong != wrong_codes_.end() && wrong->second >= config_.max_wrong_codes) {
                ++rejected_;
                return;
            }
        }
        auto s = sessions_.find(code);
        if (s == sessions_.end()) ++wrong_codes_[from.network()];
        const auto same_source = [&] {
            const Address source = from.network();
            return static_cast<size_t>(std::count_if(s->second.begin() + 1, s->second.end(), [&](uint32_t id) { return by_id_.at(id).network() == source; }));
        };
        if (s == sessions_.end() || s->second.size() >= config_.max_clients ||
            (config_.max_per_source_in_session && same_source() >= config_.max_per_source_in_session)) {
            reply(kNoJoin, nonce, {});
            return;
        }
        c.code = code;
        s->second.push_back(c.id);
        reply(kJoined, nonce, {c.id, s->second.front()});
    }
    by_id_[c.id] = from;
    ++per_source_[from.network()];
    clients_[from] = c;
}

}  // namespace rac::net
