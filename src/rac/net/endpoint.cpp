// rac::net's Endpoint (endpoint.h): the handshake, the channels, acknowledgements, discovery. The packets' layout is
// docs/online.md section 9.2; every read of a datagram is bounds-checked, and a datagram that does not parse is dropped
// and counted, never trusted in part.
#include "endpoint.h"

#include <algorithm>
#include <cstring>
#include <random>
#include <string>

#include "crypto.h"

namespace rac::net {

namespace {

constexpr size_t kSentRing = 4096;          // packets remembered for their acknowledgement
constexpr uint16_t kReceiveWindow = 1024;   // reliable ids buffered ahead of the next expected one
constexpr uint64_t kCookieBucketUs = 10'000'000;
constexpr uint64_t kNewSessionEveryUs = 1'000'000;  // from an address that is connected
constexpr size_t kMaxReliableQueue = 32768;  // (below 65,536: a queued id is its index from the front)
constexpr int kDisconnectCopies = 3;
constexpr uint8_t kDataAcks = 1;  // DATA's flags: the ack fields are valid
constexpr uint8_t kDataCumulative = 2;  // DATA's flags: a u16 follows the ack fields, the next reliable id expected
                                        // (only to a peer that agreed engine.cumulative_ack: an older one would misread it)
constexpr int kAckEvery = 16;           // packets received from a peer in one update before an ack goes back at once
constexpr int kMaxBackoffShift = 1;     // a reliable message sent again waits twice the resend delay
constexpr uint64_t kMaxResendDelayUs = 500'000;
// an encrypted packet: magic, kind, connection id, counter (the associated data), then the cipher text and its MAC
constexpr size_t kSealedHeader = 4 + 1 + 4 + 8;
constexpr size_t kMaxPlain = kMaxPacketSize - kSealedHeader - crypto::kMacSize;

void header(Writer& w, PacketKind kind) {
    w.u32(kMagic);
    w.u8(static_cast<uint8_t>(kind));
}

void pad_to(std::vector<uint8_t>& buf, size_t size) {
    if (buf.size() < size) buf.resize(size, 0);
}

// whether an engine message type may travel on a connection with this negotiation (game types always)
bool type_agreed(const Negotiation& n, uint32_t type) {
    if (type >= kFirstGameMessageType) return true;
    if (is_session_message_type(type)) return n.version_of("engine.session") != 0;
    if (type >= kFirstProgressMessageType && type <= kLastProgressMessageType) return n.version_of(kCapabilityProgress) != 0;
    if (type >= kFirstPresenceMessageType && type <= kLastPresenceMessageType) return n.version_of(kCapabilityPresence) != 0;
    if (type == kStartGateMessageType) return n.version_of(kCapabilityStartGate) != 0;
    if (type >= kFirstChatMessageType && type <= kLastChatMessageType) return n.version_of(kCapabilityChat) != 0;
    if (type >= kFirstScreenMessageType && type <= kLastScreenMessageType) return n.version_of(kCapabilityScreen) != 0;
    if (type >= kFirstServiceMessageType && type <= kLastServiceMessageType) return n.version_of(kCapabilityLockstep) != 0;
    return false;
}

}  // namespace

struct Endpoint::Peer {
    enum class State { kConnecting, kConfirming, kConnected };
    PeerId id = kNoPeer;
    State state = State::kConnecting;
    Address address;
    uint64_t nonce = 0;
    uint32_t connection = 0;
    uint64_t cookie_bucket = 0, cookie = 0;
    uint64_t started = 0, last_heard = 0, last_sent = 0, handshake_sent = 0;
    Hello hello;
    Negotiation negotiation;
    PeerStats stats;

    // the key exchange (online.md 9.10): this side's key pair for the handshake, then the connection's two keys
    crypto::KeyPair keys{};
    uint8_t peer_pub[crypto::kKeySize] = {};
    uint8_t tx_key[crypto::kKeySize] = {}, rx_key[crypto::kKeySize] = {};
    uint64_t tx_counter = 0;
    uint64_t rx_counter = 0, rx_seen = 0;  // the highest counter received, plus one; bit i: rx_counter - 1 - i received
    uint8_t proof[crypto::kProofSize] = {};  // a host's, for a repeated ACCEPT
    bool unproven = false;                   // a guest: something answered without the host's key
    ~Peer() {
        crypto::wipe(&keys, sizeof keys);
        crypto::wipe(tx_key, sizeof tx_key);
        crypto::wipe(rx_key, sizeof rx_key);
    }

    // sending
    uint16_t next_seq = 0;
    struct Sent {
        bool used = false;
        bool acked = false;
        uint16_t seq = 0;
        uint64_t time = 0;
        uint32_t path = 0;  // (the transport's: Transport::last_path)
        std::vector<uint16_t> reliable;
    };
    std::vector<Sent> sent = std::vector<Sent>(kSentRing);
    uint16_t next_reliable = 0;
    std::deque<Outgoing> reliable;          // in id order; the acknowledged ones leave from the front
    std::vector<Outgoing> unreliable;       // this update's kUnreliable and kSequenced
    std::unordered_map<uint32_t, uint16_t> sequenced_next;

    // receiving
    bool have_remote = false;
    uint16_t remote_seq = 0;
    uint32_t remote_bits = 0;  // bit i: remote_seq - 1 - i received
    bool ack_owed = false;
    int received_unacked = 0;  // (packets received since the last packet sent to it: kAckEvery)
    uint16_t expected_reliable = 0;
    std::map<uint16_t, std::pair<uint32_t, std::vector<uint8_t>>> reliable_ahead;
    std::unordered_map<uint32_t, uint16_t> sequenced_last;
    // the block being put together (its pieces come in order on the reliable channel)
    bool block_open = false;
    uint32_t block_type = 0;
    std::vector<uint8_t> block;
    size_t block_size = 0;

    uint64_t resend_delay() const {
        return stats.rtt_us ? stats.rtt_us + stats.rtt_us / 4 + 15'000 : 200'000;
    }
};

Endpoint::Endpoint(std::unique_ptr<Transport> transport, EndpointConfig config)
    : transport_(std::move(transport)), config_(std::move(config)) {
    if (!transport_) {
        error_ = "no transport";
        return;
    }
    // the engine's own capabilities (protocol.h)
    bool has_block = false;
    for (const Capability& c : config_.hello.capabilities) has_block = has_block || c.id == kCapabilityBlock;
    if (!has_block) config_.hello.capabilities.push_back({kCapabilityBlock, 1, false});
    bool has_cumulative = false;  // (a Hello that lists it already, at version 0 too, keeps its own: tests of older peers)
    for (const Capability& c : config_.hello.capabilities) has_cumulative = has_cumulative || c.id == kCapabilityCumulativeAck;
    if (!has_cumulative) config_.hello.capabilities.push_back({kCapabilityCumulativeAck, 1, false});
    std::vector<uint8_t> probe;
    Writer w(probe);
    write_hello(w, config_.hello);
    hello_bytes_ = probe;
    if (config_.listen && config_.host_key) error_ = "host_key is for an endpoint that only connects";
    if (probe.size() > kMaxHelloSize) error_ = "the Hello is " + std::to_string(probe.size()) + " bytes, more than kMaxHelloSize";
    if (config_.info.size() > kMaxInfoSize) error_ = "the discovery info is larger than kMaxInfoSize";
    if (config_.reliable_window == 0 || config_.reliable_window > kReceiveWindow / 2) config_.reliable_window = 256;
    rng_ = config_.seed;
    if (rng_ == 0) {
        std::random_device rd;
        rng_ = (static_cast<uint64_t>(rd()) << 32) ^ rd();
    }
    random_secret(secret_, sizeof secret_);
    if (config_.listen) new_keypair(identity_);
}

HostKey Endpoint::host_key() const {
    HostKey k;
    std::copy(std::begin(identity_.pub), std::end(identity_.pub), k.begin());
    return k;
}

// what a host's proof is made of: everything of the handshake that the connection stands on, so none of it can be changed on
// the way
std::vector<uint8_t> Endpoint::proof_text(const Peer& p, const uint8_t* host_key, const uint8_t* guest_pub, const uint8_t* host_pub,
                                          const std::vector<uint8_t>& guest_hello, const std::vector<uint8_t>& host_hello) const {
    std::vector<uint8_t> text;
    Writer w(text);
    w.str("rac::net 1 host");
    w.bytes(host_key, crypto::kKeySize);
    w.bytes(guest_pub, crypto::kKeySize);
    w.bytes(host_pub, crypto::kKeySize);
    w.u64(p.nonce);
    w.u32(p.connection);
    w.blob(guest_hello.data(), guest_hello.size());
    w.blob(host_hello.data(), host_hello.size());
    return text;
}

// Secrets (the cookie key, the key pairs): the OS's random source, or with a seed the seed's sequence (tests only: a seeded
// endpoint's keys are predictable)
void Endpoint::random_secret(uint8_t* out, size_t size) {
    if (config_.seed == 0 && crypto::random_bytes(out, size)) return;
    if (config_.seed == 0) error_ = "the OS's random source failed";
    for (size_t i = 0; i < size; i += 8) {
        const uint64_t v = next_random();
        for (size_t k = 0; k < 8 && i + k < size; ++k) out[i + k] = static_cast<uint8_t>(v >> (8 * k));
    }
}

void Endpoint::new_keypair(crypto::KeyPair& k) {
    uint8_t secret[crypto::kKeySize];
    random_secret(secret, sizeof secret);
    crypto::make_keypair(k, secret);
    crypto::wipe(secret, sizeof secret);
}

void Endpoint::send_sealed(Peer& p, PacketKind kind, const uint8_t* plain, size_t size) {
    std::vector<uint8_t> buf;
    Writer w(buf);
    header(w, kind);
    w.u32(p.connection);
    w.u64(p.tx_counter++);
    const size_t at = buf.size();
    buf.resize(at + size + crypto::kMacSize);
    crypto::seal(p.tx_key, p.tx_counter - 1, buf.data(), at, plain, size, buf.data() + at);
    transport_->send(p.address, buf.data(), buf.size());
}

// the peer, and the packet's plain text, of a sealed packet whose connection id and counter r has just read; null when it
// is not this connection's, not authentic, or not new: a copy, or more than 64 packets behind the newest
Endpoint::Peer* Endpoint::open_sealed(const Address& from, const uint8_t* packet, Reader& r, std::vector<uint8_t>& plain) {
    const uint32_t connection = r.u32();
    const uint64_t counter = r.u64();
    Peer* p = find(from);
    if (!r.ok() || !p || p->state != Peer::State::kConnected || p->connection != connection ||
        r.left() < crypto::kMacSize)
        return nullptr;
    const size_t size = r.left() - crypto::kMacSize;
    plain.resize(size);
    if (!crypto::open(p->rx_key, counter, packet, kSealedHeader, r.cursor(), size, plain.data())) return nullptr;
    // the counter never wraps, the packets' 16-bit sequence does: without this a packet recorded long ago would look new
    if (counter >= p->rx_counter) {
        const uint64_t ahead = counter - p->rx_counter + 1;
        p->rx_seen = ahead >= 64 ? 1 : (p->rx_seen << ahead) | 1;
        p->rx_counter = counter + 1;
        return p;
    }
    const uint64_t behind = p->rx_counter - 1 - counter;
    if (behind >= 64 || (p->rx_seen >> behind & 1)) {
        ++p->stats.packets_duplicate;
        return nullptr;
    }
    p->rx_seen |= uint64_t{1} << behind;
    return p;
}

Endpoint::~Endpoint() { crypto::wipe(&identity_, sizeof identity_); }

uint64_t Endpoint::next_random() {
    uint64_t z = (rng_ += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

Endpoint::Peer* Endpoint::find(const Address& a) {
    auto it = by_address_.find(a);
    return it == by_address_.end() ? nullptr : peers_[it->second].get();
}

// --- the public calls ---

PeerId Endpoint::connect(const Address& to, uint64_t now) {
    if (!valid() || !to.valid()) return kNoPeer;
    if (Peer* old = find(to)) return old->id;  // (one connection per address)
    auto p = std::make_unique<Peer>();
    p->id = next_peer_++;
    p->address = to;
    p->nonce = next_random();
    new_keypair(p->keys);
    p->started = now;
    p->last_heard = now;
    const PeerId id = p->id;
    by_address_[to] = id;
    peers_[id] = std::move(p);
    send_handshake(*peers_[id], now);
    return id;
}

void Endpoint::disconnect(PeerId id, uint64_t, Reason why) {
    auto it = peers_.find(id);
    if (it == peers_.end()) return;
    Peer& p = *it->second;
    if (p.state == Peer::State::kConnected) {
        const uint8_t reason = static_cast<uint8_t>(is_close_reason(why) ? why : Reason::kRemoteClose);
        for (int i = 0; i < kDisconnectCopies; ++i) send_sealed(p, PacketKind::kDisconnect, &reason, 1);
    }
    drop(id, Reason::kLocalClose);
}

bool Endpoint::send(PeerId id, Channel channel, uint32_t type, const void* data, size_t size) {
    auto it = peers_.find(id);
    if (it == peers_.end() || it->second->state != Peer::State::kConnected || size > kMaxMessageSize) return false;
    if (static_cast<uint8_t>(channel) > 2) return false;
    Peer& p = *it->second;
    Outgoing m;
    m.channel = channel;
    m.type = type;
    m.data.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    if (channel == Channel::kReliable) {
        if (p.reliable.size() >= kMaxReliableQueue) return false;
        m.id = p.next_reliable++;
        p.reliable.push_back(std::move(m));
        p.stats.reliable_pending = p.reliable.size();
    } else {
        if (channel == Channel::kSequenced) {
            if (p.sequenced_next.size() >= config_.max_sequenced_types && !p.sequenced_next.count(type)) return false;
            m.id = p.sequenced_next[type]++;
        }
        p.unreliable.push_back(std::move(m));
    }
    return true;
}

void Endpoint::broadcast(Channel channel, uint32_t type, const void* data, size_t size) {
    for (auto& [id, p] : peers_)
        if (p->state == Peer::State::kConnected) send(id, channel, type, data, size);
}

bool Endpoint::send_block(PeerId id, uint32_t type, const void* data, size_t size) {
    auto it = peers_.find(id);
    if (it == peers_.end() || it->second->state != Peer::State::kConnected || size > kMaxBlockSize ||
        !type_agreed(it->second->negotiation, type))
        return false;
    Peer& p = *it->second;
    if (p.negotiation.version_of(kCapabilityBlock) == 0) return false;
    // each piece: the block's type, its whole size and the piece's offset (u32 each), then the bytes
    constexpr size_t kHead = 12, kPiece = kMaxMessageSize - kHead;
    const size_t pieces = size == 0 ? 1 : (size + kPiece - 1) / kPiece;
    if (p.reliable.size() + pieces > kMaxReliableQueue) return false;
    const auto* bytes = static_cast<const uint8_t*>(data);
    std::vector<uint8_t> buf;
    for (size_t i = 0; i < pieces; ++i) {
        const size_t off = i * kPiece, n = std::min(kPiece, size - off);
        buf.clear();
        Writer w(buf);
        w.u32(type);
        w.u32(static_cast<uint32_t>(size));
        w.u32(static_cast<uint32_t>(off));
        if (n) w.bytes(bytes + off, n);
        send(id, Channel::kReliable, kEngineBlockPart, buf.data(), buf.size());
    }
    return true;
}

void Endpoint::discover(const Address& where, uint64_t) {
    const uint64_t nonce = next_random();
    discover_nonces_.push_back(nonce);
    if (discover_nonces_.size() > 8) discover_nonces_.erase(discover_nonces_.begin());
    std::vector<uint8_t> buf;
    Writer w(buf);
    header(w, PacketKind::kDiscover);
    w.u16(kProtocolMajor);
    w.u16(kProtocolMinor);
    w.u32(config_.hello.game_id);
    w.u64(nonce);
    pad_to(buf, kMinDiscoverSize);
    transport_->send(where, buf.data(), buf.size());
}

void Endpoint::update(uint64_t now) {
    if (!valid()) return;
    transport_->poll(now);
    uint8_t buf[kMaxPacketSize + 1];
    Address from;
    int n;
    // (what is left waits for the next update)
    for (size_t taken = 0; taken < kMaxDatagramsAnUpdate && (n = transport_->receive(from, buf, sizeof buf)) >= 0; ++taken) {
        if (static_cast<size_t>(n) > kMaxPacketSize) {  // (larger than any packet of ours)
            ++rejected_;
            continue;
        }
        receive_datagram(from, buf, static_cast<size_t>(n), now);
        // (a peer that sent many packets since the last update is answered now, not after the whole batch: the packet
        // acks name the last 33 packets only, docs/online.md 9.19)
        for (auto& [id, q] : peers_)
            if (q->state == Peer::State::kConnected && q->received_unacked >= kAckEvery) flush(*q, now);
    }
    std::vector<PeerId> ids;
    for (auto& [id, p] : peers_) ids.push_back(id);
    for (PeerId id : ids) {
        auto it = peers_.find(id);
        if (it == peers_.end()) continue;
        Peer& p = *it->second;
        if (now - p.last_heard > config_.timeout_us) {
            // (the detail says how long the peer was silent, by this update's clock: a clock that went back shows here)
            const int64_t silent_ms = (static_cast<int64_t>(now) - static_cast<int64_t>(p.last_heard)) / 1000;
            if (p.unproven) {
                drop(id, Reason::kTimeout,
                     "what answers is not the host this game was listed by, or its handshake was changed on the way");
                continue;
            }
            drop(id, Reason::kTimeout, "heard " + std::to_string(silent_ms) + " ms ago; packets received " +
                                           std::to_string(p.stats.packets_received));
            continue;
        }
        if (p.state == Peer::State::kConnected) {
            flush(p, now);
        } else if (now - p.handshake_sent >= config_.handshake_retry_us) {
            send_handshake(p, now);
        }
    }
}

void Endpoint::send_now(uint64_t now) {
    if (!valid()) return;
    for (auto& [id, p] : peers_)
        if (p->state == Peer::State::kConnected && !p->unreliable.empty()) flush(*p, now);
}

bool Endpoint::poll(Event& out) {
    if (events_.empty()) return false;
    out = std::move(events_.front());
    events_.pop_front();
    return true;
}

std::vector<PeerId> Endpoint::peers() const {
    std::vector<PeerId> r;
    for (auto& [id, p] : peers_)
        if (p->state == Peer::State::kConnected) r.push_back(id);
    return r;
}

bool Endpoint::connected(PeerId id) const {
    auto it = peers_.find(id);
    return it != peers_.end() && it->second->state == Peer::State::kConnected;
}

Address Endpoint::address(PeerId id) const {
    auto it = peers_.find(id);
    return it == peers_.end() ? Address{} : it->second->address;
}

const Negotiation* Endpoint::negotiation(PeerId id) const {
    return connected(id) ? &peers_.at(id)->negotiation : nullptr;
}

const Hello* Endpoint::remote_hello(PeerId id) const {
    return connected(id) ? &peers_.at(id)->hello : nullptr;
}

const PeerStats* Endpoint::stats(PeerId id) const {
    auto it = peers_.find(id);
    return it == peers_.end() ? nullptr : &it->second->stats;
}

void Endpoint::drop(PeerId id, Reason reason, const std::string& detail) {
    auto it = peers_.find(id);
    if (it == peers_.end()) return;
    Event e;
    e.kind = Event::Kind::kDisconnected;
    e.peer = id;
    e.address = it->second->address;
    e.reason = reason;
    e.detail = detail;
    events_.push_back(std::move(e));
    by_address_.erase(it->second->address);
    peers_.erase(it);
}

// --- the handshake ---

void Endpoint::send_handshake(Peer& p, uint64_t now) {
    std::vector<uint8_t> buf;
    Writer w(buf);
    const bool confirm = p.state == Peer::State::kConfirming;
    header(w, confirm ? PacketKind::kConfirm : PacketKind::kConnect);
    // (the frozen prefix: every major's server reads these four values, so it can refuse an old or new client by name)
    w.u16(kProtocolMajor);
    w.u16(kProtocolMinor);
    w.u64(p.nonce);
    if (confirm) {
        w.u64(p.cookie_bucket);
        w.u64(p.cookie);
        w.bytes(p.keys.pub, crypto::kKeySize);
    }
    write_hello(w, config_.hello);
    pad_to(buf, kMinConnectSize);
    transport_->send(p.address, buf.data(), buf.size());
    p.handshake_sent = now;
}

void Endpoint::send_refuse(const Address& to, uint64_t nonce, Reason reason, const std::string& detail) {
    std::vector<uint8_t> buf;
    Writer w(buf);
    header(w, PacketKind::kRefuse);
    w.u64(nonce);
    w.u16(kProtocolMajor);
    w.u16(kProtocolMinor);
    w.u8(static_cast<uint8_t>(reason));
    w.str(std::string_view(detail).substr(0, kMaxDetailSize));
    transport_->send(to, buf.data(), buf.size());
}

void Endpoint::receive_datagram(const Address& from, const uint8_t* data, size_t size, uint64_t now) {
    Reader r(data, size);
    if (r.u32() != kMagic || !r.ok()) {
        ++rejected_;
        return;
    }
    if (config_.listen && config_.hear && !find(from) && !config_.hear(from)) {
        ++rejected_;
        return;
    }
    const auto kind = static_cast<PacketKind>(r.u8());
    const uint64_t before = rejected_;
    switch (kind) {
        case PacketKind::kConnect: on_connect(from, r, false, now); break;
        case PacketKind::kChallenge: on_challenge(from, r, now); break;
        case PacketKind::kConfirm: on_connect(from, r, true, now); break;
        case PacketKind::kAccept: on_accept(from, r, now); break;
        case PacketKind::kRefuse: on_refuse(from, r); break;
        case PacketKind::kData: on_data(from, data, r, now); break;
        case PacketKind::kDisconnect: on_disconnect(from, data, r); break;
        case PacketKind::kDiscover: on_discover(from, r); break;
        case PacketKind::kAnnounce: on_announce(from, r); break;
        default: ++rejected_; return;  // (a kind of a later minor this build does not know)
    }
    if (!r.ok() && rejected_ == before) ++rejected_;
}

void Endpoint::on_connect(const Address& from, Reader& r, bool confirm, uint64_t now) {
    const uint16_t major = r.u16();
    const uint16_t minor = r.u16();
    (void)minor;
    const uint64_t nonce = r.u64();
    if (!r.ok()) return;
    if (r.left() + 4 + 1 + 2 + 2 + 8 < kMinConnectSize) {  // (not padded: an amplification attempt or a broken client)
        ++rejected_;
        return;
    }
    if (!config_.listen) {
        send_refuse(from, nonce, Reason::kNotListening, {});
        return;
    }
    if (major != kProtocolMajor) {
        send_refuse(from, nonce, Reason::kVersion, {});
        return;
    }
    if (!confirm) {
        // stateless: the cookie proves the address on the confirmation
        const uint64_t bucket = now / kCookieBucketUs;
        std::vector<uint8_t> buf;
        Writer w(buf);
        header(w, PacketKind::kChallenge);
        w.u64(nonce);
        w.u64(bucket);
        w.u64(handshake_cookie(secret_, from, nonce, bucket));
        transport_->send(from, buf.data(), buf.size());
        return;
    }
    const uint64_t bucket = r.u64();
    const uint64_t cookie = r.u64();
    const uint8_t* client_pub = r.take(crypto::kKeySize);
    const uint8_t* hello_at = r.cursor();
    Hello hello;
    if (!read_hello(r, hello) || !client_pub) {
        ++rejected_;
        return;
    }
    const std::vector<uint8_t> guest_hello(hello_at, r.cursor());
    const uint64_t current = now / kCookieBucketUs;
    if ((bucket != current && bucket + 1 != current) || cookie != handshake_cookie(secret_, from, nonce, bucket)) {
        ++rejected_;
        return;
    }
    auto send_accept = [&](const Peer& p) {
        std::vector<uint8_t> buf;
        Writer w(buf);
        header(w, PacketKind::kAccept);
        w.u64(p.nonce);
        w.u32(p.connection);
        w.bytes(p.keys.pub, crypto::kKeySize);
        w.bytes(hello_bytes_.data(), hello_bytes_.size());
        w.bytes(identity_.pub, crypto::kKeySize);
        w.bytes(p.proof, crypto::kProofSize);
        transport_->send(from, buf.data(), buf.size());
    };
    if (Peer* old = find(from)) {
        if (old->nonce == nonce && old->state == Peer::State::kConnected) {  // (our ACCEPT was lost: again)
            send_accept(*old);
            return;
        }
        if (old->state == Peer::State::kConnected) {
            // (once a second for an address, whose handshake is sent again until then)
            if (now - old->started < kNewSessionEveryUs) {
                ++rejected_;
                return;
            }
            drop(old->id, Reason::kRemoteClose);  // (the same address, a new session: the old one is over)
        } else {
            // both sides connecting to each other: the lower nonce's connection wins, the other side's is dropped
            if (old->nonce < nonce) return;
            drop(old->id, Reason::kRemoteClose);
        }
    }
    Negotiation n = negotiate(config_.hello, hello);
    if (!n.ok()) {
        send_refuse(from, nonce, n.reason, n.detail);
        return;
    }
    if (peers().size() >= config_.max_peers + config_.spare_peers) {
        send_refuse(from, nonce, Reason::kFull, {});
        return;
    }
    if (config_.accept && !config_.accept(from, hello)) {
        send_refuse(from, nonce, Reason::kRejected, {});
        return;
    }
    if (config_.vet) {
        if (std::string why = config_.vet(hello); !why.empty()) {
            send_refuse(from, nonce, Reason::kRejected, why);
            return;
        }
    }
    auto p = std::make_unique<Peer>();
    p->id = next_peer_++;
    p->state = Peer::State::kConnected;
    p->address = from;
    p->nonce = nonce;
    p->connection = static_cast<uint32_t>(next_random()) | 1u;  // (never 0)
    p->started = p->last_heard = p->last_sent = now;
    p->hello = std::move(hello);
    p->negotiation = std::move(n);
    new_keypair(p->keys);
    std::memcpy(p->peer_pub, client_pub, crypto::kKeySize);
    if (!crypto::derive_keys(p->keys.secret, client_pub, client_pub, p->keys.pub, nonce, p->rx_key, p->tx_key)) {
        ++rejected_;  // (a low-order public key: no connection)
        return;
    }
    const std::vector<uint8_t> text = proof_text(*p, identity_.pub, client_pub, p->keys.pub, guest_hello, hello_bytes_);
    if (!crypto::host_proof(identity_.secret, client_pub, text.data(), text.size(), p->proof)) {
        ++rejected_;
        return;
    }
    crypto::wipe(p->keys.secret, crypto::kKeySize);  // (kept: the public key, for a repeated ACCEPT)
    send_accept(*p);
    Event e;
    e.kind = Event::Kind::kConnected;
    e.peer = p->id;
    e.address = from;
    events_.push_back(std::move(e));
    by_address_[from] = p->id;
    peers_[p->id] = std::move(p);
}

void Endpoint::on_challenge(const Address& from, Reader& r, uint64_t now) {
    const uint64_t nonce = r.u64();
    const uint64_t bucket = r.u64();
    const uint64_t cookie = r.u64();
    Peer* p = find(from);
    if (!r.ok() || !p || p->nonce != nonce || p->state == Peer::State::kConnected) {
        ++rejected_;
        return;
    }
    p->cookie_bucket = bucket;
    p->cookie = cookie;
    p->state = Peer::State::kConfirming;
    p->last_heard = now;
    send_handshake(*p, now);
}

void Endpoint::on_accept(const Address& from, Reader& r, uint64_t now) {
    const uint64_t nonce = r.u64();
    const uint32_t connection = r.u32();
    const uint8_t* server_pub = r.take(crypto::kKeySize);
    const uint8_t* hello_at = r.cursor();
    Hello hello;
    const bool hello_ok = read_hello(r, hello);
    Peer* p = find(from);
    if (!r.ok() || !hello_ok || !server_pub || !p || p->nonce != nonce) {
        ++rejected_;
        return;
    }
    if (p->state == Peer::State::kConnected) return;  // (a copy)
    if (config_.host_key) {
        // (a wrong answer is not the end: the host's own may still come)
        const std::vector<uint8_t> host_hello(hello_at, r.cursor());
        const uint8_t* key = r.take(crypto::kKeySize);
        const uint8_t* proof = r.take(crypto::kProofSize);
        p->connection = connection;
        const std::vector<uint8_t> text =
            proof_text(*p, config_.host_key->data(), p->keys.pub, server_pub, hello_bytes_, host_hello);
        uint8_t expected[crypto::kProofSize];
        if (!key || !proof || !crypto::same(key, config_.host_key->data()) ||
            !crypto::host_proof(p->keys.secret, key, text.data(), text.size(), expected) || !crypto::same(proof, expected)) {
            p->unproven = true;
            ++rejected_;
            return;
        }
    }
    Negotiation n = negotiate(config_.hello, hello);
    if (!n.ok()) {  // (the server agreed and we do not: the same function on both sides, so a bug or a lie)
        drop(p->id, n.reason, n.detail);
        return;
    }
    if (config_.vet) {
        if (std::string why = config_.vet(hello); !why.empty()) {
            drop(p->id, Reason::kRejected, why);
            return;
        }
    }
    if (!crypto::derive_keys(p->keys.secret, server_pub, p->keys.pub, server_pub, nonce, p->tx_key, p->rx_key)) {
        ++rejected_;
        return;
    }
    crypto::wipe(p->keys.secret, crypto::kKeySize);
    std::memcpy(p->peer_pub, server_pub, crypto::kKeySize);
    p->state = Peer::State::kConnected;
    p->unproven = false;
    p->connection = connection;
    p->hello = std::move(hello);
    p->negotiation = std::move(n);
    p->last_heard = p->last_sent = now;
    p->ack_owed = true;  // (the first DATA tells the server its ACCEPT arrived)
    Event e;
    e.kind = Event::Kind::kConnected;
    e.peer = p->id;
    e.address = from;
    events_.push_back(std::move(e));
}

void Endpoint::on_refuse(const Address& from, Reader& r) {
    const uint64_t nonce = r.u64();
    r.u16();
    r.u16();
    const auto reason = static_cast<Reason>(r.u8());
    std::string detail = r.str(kMaxDetailSize);
    Peer* p = find(from);
    if (!r.ok() || !p || p->nonce != nonce || p->state == Peer::State::kConnected) {
        ++rejected_;
        return;
    }
    drop(p->id, reason == Reason::kNone ? Reason::kRejected : reason, detail);
}

void Endpoint::on_disconnect(const Address& from, const uint8_t* packet, Reader& r) {
    std::vector<uint8_t> plain;
    Peer* p = open_sealed(from, packet, r, plain);
    if (!p || plain.size() != 1) {
        ++rejected_;
        return;
    }
    const Reason why = static_cast<Reason>(plain[0]);
    drop(p->id, is_close_reason(why) ? why : Reason::kRemoteClose);
}

// --- discovery ---

void Endpoint::on_discover(const Address& from, Reader& r) {
    r.u16();
    r.u16();
    const uint32_t game = r.u32();
    const uint64_t nonce = r.u64();
    if (!r.ok() || r.left() + 4 + 1 + 2 + 2 + 4 + 8 < kMinDiscoverSize) {
        ++rejected_;
        return;
    }
    if (!config_.listen || !config_.discoverable || game != config_.hello.game_id) return;
    std::vector<uint8_t> buf;
    Writer w(buf);
    header(w, PacketKind::kAnnounce);
    w.u64(nonce);
    w.u16(kProtocolMajor);
    w.u16(kProtocolMinor);
    w.u32(config_.hello.game_id);
    w.str(std::string_view(config_.hello.build).substr(0, kMaxBuildSize));
    w.u16(static_cast<uint16_t>(std::min<size_t>({peers().size(), config_.max_peers, 0xffff})));
    w.u16(static_cast<uint16_t>(std::min<size_t>(config_.max_peers, 0xffff)));
    w.blob(config_.info.data(), config_.info.size());
    transport_->send(from, buf.data(), buf.size());
}

void Endpoint::on_announce(const Address& from, Reader& r) {
    Event e;
    e.kind = Event::Kind::kServerFound;
    e.address = from;
    const uint64_t nonce = r.u64();
    e.protocol_major = r.u16();
    e.protocol_minor = r.u16();
    e.game_id = r.u32();
    e.build = r.str(kMaxBuildSize);
    e.peers = r.u16();
    e.max_peers = r.u16();
    const size_t n = r.blob_size(kMaxInfoSize);
    const uint8_t* info = r.take(n);
    if (!r.ok() || std::find(discover_nonces_.begin(), discover_nonces_.end(), nonce) == discover_nonces_.end()) {
        ++rejected_;
        return;
    }
    e.data.assign(info, info + n);
    events_.push_back(std::move(e));
}

// --- connected: data ---

void Endpoint::on_data(const Address& from, const uint8_t* packet, Reader& outer, uint64_t now) {
    std::vector<uint8_t> plain;
    Peer* p = open_sealed(from, packet, outer, plain);
    if (!p) {
        ++rejected_;
        return;
    }
    Reader r(plain.data(), plain.size());
    const uint16_t seq = r.u16();
    const uint8_t flags = r.u8();
    const uint16_t ack = r.u16();
    const uint32_t ack_bits = r.u32();
    const bool has_cumulative = (flags & kDataCumulative) != 0;  // (self-describing: read whenever the bit is set)
    const uint16_t cumulative = has_cumulative ? r.u16() : 0;
    // parse every message first: a packet that does not parse to its end is dropped whole, nothing of it delivered
    struct In {
        Channel channel;
        uint32_t type;
        uint16_t id;
        const uint8_t* data;
        size_t size;
        bool known;
    };
    std::vector<In> in;
    while (r.left() > 0) {
        const uint64_t h = r.varint();
        const size_t len = r.blob_size(kMaxPacketSize);
        const uint8_t* body = r.take(len);
        if (!r.ok()) break;
        In m{};
        const uint64_t channel = h & 3;
        const uint64_t type = h >> 2;
        m.known = channel <= 2 && type <= 0xffffffffu;
        if (!m.known) {
            in.push_back(m);
            continue;
        }
        m.channel = static_cast<Channel>(channel);
        m.type = static_cast<uint32_t>(type);
        Reader b(body, len);
        if (m.channel != Channel::kUnreliable) m.id = b.u16();
        if (!b.ok()) {
            r.skip(r.left() + 1);  // (fail the packet)
            break;
        }
        m.data = b.cursor();
        m.size = b.left();
        if (m.size > kMaxMessageSize) {
            r.skip(r.left() + 1);
            break;
        }
        in.push_back(m);
    }
    if (!r.ok()) {
        ++rejected_;
        return;
    }

    // the packet's own sequence: a copy, or one too old to acknowledge, is dropped whole
    if (!p->have_remote) {
        p->have_remote = true;
        p->remote_seq = seq;
        p->remote_bits = 0;
    } else if (seq_newer(seq, p->remote_seq)) {
        const uint16_t shift = static_cast<uint16_t>(seq - p->remote_seq);
        p->remote_bits = shift >= 32 ? 0 : (p->remote_bits << shift);
        if (shift <= 32) p->remote_bits |= 1u << (shift - 1);
        p->remote_seq = seq;
    } else {
        const uint16_t back = static_cast<uint16_t>(p->remote_seq - seq);
        if (back == 0 || back > 32 || (p->remote_bits & (1u << (back - 1)))) {
            ++p->stats.packets_duplicate;
            p->last_heard = now;
            return;
        }
        p->remote_bits |= 1u << (back - 1);
    }
    p->last_heard = now;
    p->ack_owed = true;
    ++p->received_unacked;
    ++p->stats.packets_received;

    // what the peer acknowledges
    auto acknowledge = [&](uint16_t s) {
        Peer::Sent& rec = p->sent[s % kSentRing];
        if (!rec.used || rec.seq != s || rec.acked) return;
        rec.acked = true;
        transport_->arrived(p->address, rec.path);
        ++p->stats.packets_acked;
        const uint64_t sample = now - rec.time;
        p->stats.rtt_us = p->stats.rtt_us ? (p->stats.rtt_us * 7 + sample) / 8 : std::max<uint64_t>(sample, 1);
        // (the queue's ids are consecutive from its front's, so an id is its own index)
        for (uint16_t id : rec.reliable) {
            if (p->reliable.empty()) break;
            const size_t at = static_cast<uint16_t>(id - p->reliable.front().id);
            if (at < p->reliable.size() && p->reliable[at].id == id) {
                p->reliable[at].ever_sent = true;
                p->reliable[at].last_sent = UINT64_MAX;  // (acknowledged: never sent again)
            }
        }
        rec.reliable.clear();
    };
    if (flags & kDataAcks) {  // (before the peer has heard from us, its ack fields mean nothing)
        acknowledge(ack);
        for (int i = 0; i < 32; ++i)
            if (ack_bits & (1u << i)) acknowledge(static_cast<uint16_t>(ack - 1 - i));
    }
    // every reliable id before the peer's next expected one arrived: acknowledged, whichever packets carried it (the
    // packet acks above cover only the last 33 packets the peer saw when it answered; a burst larger than that, or an
    // answer that comes late, left messages it had received unacknowledged, sent again for ever: docs/online.md 9.19)
    if (has_cumulative && (flags & kDataAcks)) {
        for (Outgoing& o : p->reliable) {
            if (!seq_newer(cumulative, o.id)) break;  // (in id order: the first not before it ends the run)
            o.ever_sent = true;
            o.last_sent = UINT64_MAX;
        }
    }
    while (!p->reliable.empty() && p->reliable.front().last_sent == UINT64_MAX) p->reliable.pop_front();
    p->stats.reliable_pending = p->reliable.size();

    // the messages
    const PeerId pid = p->id;
    auto deliver = [&](Channel c, uint32_t type, const uint8_t* data, size_t size) {
        if (type == kEngineBlockPart && c == Channel::kReliable && p->negotiation.version_of(kCapabilityBlock)) {
            Reader b(data, size);
            const uint32_t btype = b.u32(), total = b.u32(), off = b.u32();
            const size_t n = b.left();
            const bool fresh = off == 0;
            // a piece that does not continue the open block (or opens one with a bad size) closes it: nothing delivered
            const bool type_ok = type_agreed(p->negotiation, btype);
            if (!b.ok() || total > kMaxBlockSize || !type_ok || static_cast<size_t>(off) + n > total ||
                (fresh ? false : (!p->block_open || btype != p->block_type || total != p->block_size ||
                                  off != p->block.size()))) {
                ++p->stats.messages_unknown;
                p->block_open = false;
                p->block.clear();
                return;
            }
            if (fresh) {
                p->block_open = true;
                p->block_type = btype;
                p->block_size = total;
                p->block.clear();
            }
            p->block.insert(p->block.end(), b.cursor(), b.cursor() + n);
            if (p->block.size() < p->block_size) return;
            p->block_open = false;
            Event e;
            e.kind = Event::Kind::kMessage;
            e.peer = pid;
            e.address = from;
            e.channel = Channel::kReliable;
            e.type = btype;
            e.data = std::move(p->block);
            p->block.clear();
            events_.push_back(std::move(e));
            return;
        }
        if (!type_agreed(p->negotiation, type)) {  // (an engine type not agreed, or unknown here)
            ++p->stats.messages_unknown;
            return;
        }
        Event e;
        e.kind = Event::Kind::kMessage;
        e.peer = pid;
        e.address = from;
        e.channel = c;
        e.type = type;
        e.data.assign(data, data + size);
        events_.push_back(std::move(e));
    };
    for (const In& m : in) {
        if (!m.known) {
            ++p->stats.messages_unknown;
            continue;
        }
        switch (m.channel) {
            case Channel::kUnreliable: deliver(m.channel, m.type, m.data, m.size); break;
            case Channel::kSequenced: {
                auto it = p->sequenced_last.find(m.type);
                if (it != p->sequenced_last.end()) {
                    if (!seq_newer(m.id, it->second)) break;
                    it->second = m.id;
                } else if (type_agreed(p->negotiation, m.type) && p->sequenced_last.size() < config_.max_sequenced_types) {
                    p->sequenced_last.emplace(m.type, m.id);
                } else {
                    ++p->stats.messages_unknown;
                    break;
                }
                deliver(m.channel, m.type, m.data, m.size);
                break;
            }
            case Channel::kReliable: {
                if (m.id == p->expected_reliable) {
                    deliver(m.channel, m.type, m.data, m.size);
                    ++p->expected_reliable;
                    for (auto it = p->reliable_ahead.find(p->expected_reliable); it != p->reliable_ahead.end();
                         it = p->reliable_ahead.find(p->expected_reliable)) {
                        deliver(Channel::kReliable, it->second.first, it->second.second.data(), it->second.second.size());
                        p->reliable_ahead.erase(it);
                        ++p->expected_reliable;
                    }
                } else if (seq_newer(m.id, p->expected_reliable) &&
                           static_cast<uint16_t>(m.id - p->expected_reliable) < kReceiveWindow) {
                    p->reliable_ahead.emplace(m.id, std::make_pair(m.type, std::vector<uint8_t>(m.data, m.data + m.size)));
                }  // (else: delivered already, a copy)
                break;
            }
        }
    }
}

void Endpoint::flush(Peer& p, uint64_t now) {
    // what goes out this update: reliable messages due (never sent, or not acknowledged within the resend delay), within
    // the window, then this update's unreliable and sequenced ones
    std::vector<Outgoing*> out;
    size_t in_window = 0;
    for (Outgoing& o : p.reliable) {
        if (in_window++ >= config_.reliable_window) break;
        if (o.last_sent == UINT64_MAX) continue;
        // (a message already sent again waits twice the resend delay, at most 0.5 s unless the round trip
        // itself is longer: a peer that cannot take a burst is not flooded with the same messages every round trip)
        const uint64_t base = p.resend_delay();
        const uint64_t wait = std::max(base, std::min(base << std::min<int>(o.resends, kMaxBackoffShift), kMaxResendDelayUs));
        if (!o.ever_sent || now - o.last_sent >= wait) {
            if (o.ever_sent) {
                ++p.stats.messages_resent;
                if (o.resends < 255) ++o.resends;
            }
            out.push_back(&o);
        }
    }
    for (Outgoing& o : p.unreliable) out.push_back(&o);
    const bool keepalive = now - p.last_sent >= config_.keepalive_us;
    if (out.empty() && !p.ack_owed && !keepalive) return;

    size_t next = 0;
    do {
        std::vector<uint8_t> buf;  // (the plain text: sealed below)
        Writer w(buf);
        const uint16_t seq = p.next_seq++;
        w.u16(seq);
        const bool cumulative = p.have_remote && p.negotiation.version_of(kCapabilityCumulativeAck) != 0;
        w.u8(static_cast<uint8_t>((p.have_remote ? kDataAcks : 0) | (cumulative ? kDataCumulative : 0)));  // (other bits: later minors)
        w.u16(p.remote_seq);
        w.u32(p.remote_bits);
        if (cumulative) w.u16(p.expected_reliable);
        Peer::Sent& rec = p.sent[seq % kSentRing];
        if (rec.used && !rec.acked) ++p.stats.packets_lost;
        rec = Peer::Sent{};
        rec.used = true;
        rec.seq = seq;
        rec.time = now;
        while (next < out.size()) {
            Outgoing& o = *out[next];
            const size_t body = o.data.size() + (o.channel == Channel::kUnreliable ? 0 : 2);
            std::vector<uint8_t> head;
            Writer hw(head);
            hw.varint((static_cast<uint64_t>(o.type) << 2) | static_cast<uint8_t>(o.channel));
            hw.varint(body);
            if (buf.size() + head.size() + body > kMaxPlain) break;
            w.bytes(head.data(), head.size());
            if (o.channel != Channel::kUnreliable) w.u16(o.id);
            w.bytes(o.data.data(), o.data.size());
            if (o.channel == Channel::kReliable) {
                o.ever_sent = true;
                o.last_sent = now;
                rec.reliable.push_back(o.id);
            }
            ++next;
        }
        send_sealed(p, PacketKind::kData, buf.data(), buf.size());
        rec.path = transport_->last_path(p.address);
        ++p.stats.packets_sent;
    } while (next < out.size());
    p.unreliable.clear();
    p.ack_owed = false;
    p.received_unacked = 0;
    p.last_sent = now;
}

}  // namespace rac::net
