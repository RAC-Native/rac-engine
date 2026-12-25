// rac::net's Session (session.h): the lobby and the player table on an Endpoint. The session's own messages are engine
// types 2 .. 8 on the reliable channel (online.md section 9.9); the table travels as a block, so it may exceed one message.
#include "session.h"

#include <algorithm>
#include <cstdio>

#include "chat.h"

namespace rac::net {

namespace {
constexpr size_t kWaitingPlaces = 16;           // peers connected that have not sent their JOIN: past these one gives its place (trim_waiting)
constexpr uint64_t kKeptOutUs = 600'000'000;    // a player removed by the host
constexpr size_t kMaxKeptOut = 256;
constexpr uint64_t kJoinWithinUs = 10'000'000;  // a peer connected this long that has not sent its JOIN gives its place back

enum : uint32_t {
    kJoin = 2,     // guest -> host: u8 count, names; then as many looks (a peer before engine.session 4 sends none, and reads none)
    kWelcome = 3,  // host -> guest: u8 member
    kState = 4,    // host -> guests (a block): the roster; then its players' looks, in its order (as kJoin's)
    kReady = 5,    // guest -> host: u8 ready
    kStart = 6,    // host -> guests: u64 seed, u32 the roster's revision
    kRelay = 7,    // guest -> host: u8 to, u8 channel, u32 type, payload
    kRelayed = 8,  // host -> guest: u8 from, u32 type, payload
    kPlayers = 9,  // guest -> host: u8 count, names (engine.session 2: the member's local players, in the lobby); looks as kJoin's
    kRelayBlock = 10,    // guest -> host, a block (engine.session 3): u8 to, u32 type, payload: for another guest
    kRelayedBlock = 11,  // host -> guest, a block (engine.session 3): u8 from, u32 type, payload
    kLooks = 12,         // guest -> host (engine.session 4): u8 count, looks, by local index
};

// a player's name as every machine shows it: one clean line (chat_text), cut between two characters. A machine of an earlier
// version may send one cut inside a character
std::string name_text(std::string_view name) {
    std::string out = chat_text(name, kMaxNameSize);
    return out.empty() && !name.empty() ? "?" : out;
}

std::string look_at(const std::vector<std::string>& looks, size_t i) {
    return i < looks.size() ? looks[i].substr(0, kMaxLookSize) : std::string();
}

// the local players' table, as kJoin and kPlayers carry it
void write_players(Writer& w, const std::vector<std::string>& names, const std::vector<std::string>& looks) {
    w.u8(static_cast<uint8_t>(names.size()));
    for (const std::string& n : names) w.str(n);
    for (size_t i = 0; i < names.size(); ++i) w.str(look_at(looks, i));
}
bool read_players(Reader& r, std::vector<std::string>& names, std::vector<std::string>& looks) {
    const uint8_t count = r.u8();
    for (uint8_t i = 0; i < count && r.ok(); ++i) names.push_back(name_text(r.str(kMaxNameSize)));
    if (r.left() > 0)
        for (uint8_t i = 0; i < count && r.ok(); ++i) looks.push_back(r.str(kMaxLookSize));
    return r.ok() && count != 0;
}

void write_roster(Writer& w, const Roster& r) {
    w.u32(r.revision);
    w.u8(static_cast<uint8_t>(r.phase));
    w.u8(r.max_players);
    w.blob(r.settings.data(), r.settings.size());
    w.varint(r.players.size());
    for (const SessionPlayer& p : r.players) {
        w.u8(p.slot);
        w.u8(p.member);
        w.u8(p.local_index);
        w.u8(p.ready ? 1 : 0);
        w.str(std::string_view(p.name).substr(0, kMaxNameSize));
    }
    for (const SessionPlayer& p : r.players) w.str(std::string_view(p.look).substr(0, kMaxLookSize));
}

bool read_roster(Reader& r, Roster& out) {
    Roster x;
    x.revision = r.u32();
    const uint8_t phase = r.u8();
    x.phase = phase == 1 ? Roster::Phase::kRunning : Roster::Phase::kLobby;
    x.max_players = r.u8();
    const size_t n = r.blob_size(kMaxSettingsSize);
    const uint8_t* s = r.take(n);
    if (s) x.settings.assign(s, s + n);
    const uint64_t count = r.varint();
    if (!r.ok() || count > kMaxPlayers || phase > 1) return false;
    uint64_t taken = 0;
    for (uint64_t i = 0; i < count && r.ok(); ++i) {
        SessionPlayer p;
        p.slot = r.u8();
        p.member = r.u8();
        p.local_index = r.u8();
        p.ready = r.u8() != 0;
        p.name = name_text(r.str(kMaxNameSize));
        if (p.slot >= kMaxPlayers || (taken >> p.slot & 1) || p.member >= kAllMembers) return false;
        taken |= uint64_t{1} << p.slot;
        x.players.push_back(std::move(p));
    }
    if (r.left() > 0)  // (a host before engine.session 4 writes none)
        for (SessionPlayer& p : x.players) p.look = r.str(kMaxLookSize);
    if (!r.ok()) return false;
    out = std::move(x);
    return true;
}

}  // namespace

std::vector<const SessionPlayer*> Roster::of_member(uint8_t member) const {
    std::vector<const SessionPlayer*> r;
    for (const SessionPlayer& p : players)
        if (p.member == member) r.push_back(&p);
    std::sort(r.begin(), r.end(), [](auto* a, auto* b) { return a->local_index < b->local_index; });
    return r;
}

Session::Session(std::unique_ptr<Transport> transport, SessionConfig config, bool host)
    : config_(std::move(config)), host_(host) {
    EndpointConfig ec = config_.endpoint;
    ec.listen = host;
    bool has = false;
    for (const Capability& c : ec.hello.capabilities) has = has || c.id == kCapabilitySession;
    if (!has) ec.hello.capabilities.push_back({kCapabilitySession, kSessionVersion, true});
    if (config_.drop_in) {
        bool d = false;
        for (const Capability& c : ec.hello.capabilities) d = d || c.id == kCapabilityDropIn;
        if (!d) ec.hello.capabilities.push_back({kCapabilityDropIn, 1, false});
    }
    if (config_.state_pack) {
        bool p = false;
        for (const Capability& c : ec.hello.capabilities) p = p || c.id == kCapabilityStatePack;
        if (!p) ec.hello.capabilities.push_back({kCapabilityStatePack, 1, false});
    }
    if (host) {
        ec.max_peers = std::min<size_t>(ec.max_peers, config_.max_players);
        ec.spare_peers = kWaitingPlaces + 1;  // (the players' places are taken by a JOIN, not by a connection)
    }
    endpoint_ = std::make_unique<Endpoint>(std::move(transport), std::move(ec));
    if (config_.local_names.empty() && !host) error_ = "a guest needs one local player at least";
    if (config_.local_names.size() > config_.max_players && host) error_ = "more local players than max_players";
    if (config_.max_players == 0 || config_.max_players > kMaxPlayers) error_ = "max_players is 1 .. 64";
    for (std::string& n : config_.local_names) n = name_text(n);
    if (host) {
        member_ = kHostMember;
        roster_.max_players = config_.max_players;
        rebuild_roster();
    }
}

Session::~Session() = default;

std::unique_ptr<Session> Session::host(std::unique_ptr<Transport> transport, SessionConfig config) {
    return std::unique_ptr<Session>(new Session(std::move(transport), std::move(config), true));
}

std::unique_ptr<Session> Session::join(std::unique_ptr<Transport> transport, SessionConfig config, const Address& host,
                                       uint64_t now) {
    std::unique_ptr<Session> s(new Session(std::move(transport), std::move(config), false));
    if (s->valid()) s->host_peer_ = s->endpoint_->connect(host, now);
    return s;
}

bool Session::drop_in_ok(PeerId joiner) const {
    if (!host_ || !config_.drop_in) return false;
    auto agreed = [&](PeerId p) {
        const Negotiation* n = endpoint_->negotiation(p);
        return n != nullptr && n->version_of(kCapabilityDropIn) >= 1;
    };
    if (!agreed(joiner)) return false;
    for (const Member& m : members_)
        if (m.joined && m.peer != joiner && !agreed(m.peer)) return false;
    return true;
}

Session::Member* Session::member_by_peer(PeerId peer) {
    for (Member& m : members_)
        if (m.peer == peer) return &m;
    return nullptr;
}

void Session::send_engine(PeerId peer, uint32_t type, const std::vector<uint8_t>& body) {
    const bool ok = body.size() <= kMaxMessageSize
        ? endpoint_->send(peer, Channel::kReliable, type, body.data(), body.size())
        : endpoint_->send_block(peer, type, body.data(), body.size());
    if (!ok) std::fprintf(stderr, "[net] session control enqueue failed type=%u bytes=%zu\n", type, body.size());
}

void Session::end(Reason reason, const std::string& detail) {
    if (ended_) return;
    ended_ = true;
    SessionEvent e;
    e.kind = SessionEvent::Kind::kEnded;
    e.reason = reason;
    e.detail = detail;
    events_.push_back(std::move(e));
}

// --- the host's table ---

void Session::rebuild_roster() {
    // slots kept by those who have one; newcomers take the lowest free slots, a member's players in order
    Roster r;
    r.revision = roster_.revision + 1;
    r.phase = roster_.phase;
    r.max_players = config_.max_players;
    r.settings = roster_.settings;
    std::vector<bool> used(config_.max_players, false);
    auto keep = [&](uint8_t member, uint8_t local, const std::string& name, const std::string& look, bool ready) {
        for (const SessionPlayer& old : roster_.players)
            if (old.member == member && old.local_index == local) {
                used[old.slot] = true;
                r.players.push_back({old.slot, member, local, ready, name, look});
                return true;
            }
        return false;
    };
    struct Want {
        uint8_t member, local;
        std::string name, look;
        bool ready;
    };
    std::vector<Want> fresh;
    auto add = [&](uint8_t member, const std::vector<std::string>& names, const std::vector<std::string>& looks, bool ready) {
        for (size_t i = 0; i < names.size(); ++i)
            if (!keep(member, static_cast<uint8_t>(i), names[i], look_at(looks, i), ready))
                fresh.push_back({member, static_cast<uint8_t>(i), names[i], look_at(looks, i), ready});
    };
    add(kHostMember, config_.local_names, config_.local_looks, ready_);
    for (const Member& m : members_)
        if (m.joined) add(m.id, m.names, m.looks, m.ready);
    for (const Want& w : fresh) {
        auto it = std::find(used.begin(), used.end(), false);
        if (it == used.end()) break;  // (join refuses before this: full)
        *it = true;
        r.players.push_back({static_cast<uint8_t>(it - used.begin()), w.member, w.local, w.ready, w.name, w.look});
    }
    std::sort(r.players.begin(), r.players.end(), [](auto& a, auto& b) { return a.slot < b.slot; });
    roster_ = std::move(r);
    SessionEvent e;
    e.kind = SessionEvent::Kind::kRosterChanged;
    events_.push_back(std::move(e));
}

void Session::broadcast_roster() {
    std::vector<uint8_t> body;
    Writer w(body);
    write_roster(w, roster_);
    for (const Member& m : members_)
        if (m.joined) send_engine(m.peer, kState, body);
}

// --- the public calls ---

void Session::set_ready(bool ready) {
    if (ended_ || roster_.phase != Roster::Phase::kLobby) return;
    ready_ = ready;
    if (host_) {
        rebuild_roster();
        broadcast_roster();
    } else if (member_ != kNoMember) {
        const std::vector<uint8_t> body{static_cast<uint8_t>(ready ? 1 : 0)};
        send_engine(host_peer_, kReady, body);
    }
}

bool Session::can_change_local_players() const {
    if (ended_ || roster_.phase != Roster::Phase::kLobby) return false;
    if (host_) return true;
    if (member_ == kNoMember) return false;
    const Negotiation* n = endpoint_->negotiation(host_peer_);
    return n && n->version_of(kCapabilitySession) >= 2;
}

bool Session::set_local_players(std::vector<std::string> names) {
    if (!can_change_local_players() || names.size() > config_.max_players || names.size() > 255) return false;
    if (!host_ && names.empty()) return false;
    for (std::string& n : names) n = name_text(n);
    const size_t mine = roster_.of_member(member_).size();
    if (roster_.players.size() - mine + names.size() > roster_.max_players) return false;
    config_.local_names = std::move(names);
    ready_ = false;
    if (host_) {
        rebuild_roster();
        broadcast_roster();
    } else {
        std::vector<uint8_t> body;
        Writer w(body);
        write_players(w, config_.local_names, config_.local_looks);
        send_engine(host_peer_, kPlayers, body);
    }
    return true;
}

bool Session::set_local_looks(std::vector<std::string> looks) {
    if (ended_ || member_ == kNoMember || looks.size() > 255) return false;
    if (!host_) {
        const Negotiation* n = endpoint_->negotiation(host_peer_);
        if (n == nullptr || n->version_of(kCapabilitySession) < 4) return false;
    }
    for (std::string& l : looks)
        if (l.size() > kMaxLookSize) l.resize(kMaxLookSize);
    config_.local_looks = std::move(looks);
    if (host_) {
        rebuild_roster();
        broadcast_roster();
    } else {
        std::vector<uint8_t> body;
        Writer w(body);
        w.u8(static_cast<uint8_t>(config_.local_looks.size()));
        for (const std::string& l : config_.local_looks) w.str(l);
        send_engine(host_peer_, kLooks, body);
    }
    return true;
}

bool Session::set_settings(const std::vector<uint8_t>& settings) {
    if (!host_ || ended_ || roster_.phase != Roster::Phase::kLobby || settings.size() > kMaxSettingsSize) return false;
    roster_.settings = settings;
    rebuild_roster();
    broadcast_roster();
    return true;
}

bool Session::start(uint64_t seed) {
    if (!host_ || ended_ || roster_.phase != Roster::Phase::kLobby) return false;
    for (const SessionPlayer& p : roster_.players)
        if (!p.ready) return false;
    roster_.phase = Roster::Phase::kRunning;
    seed_ = seed;
    rebuild_roster();
    broadcast_roster();
    std::vector<uint8_t> body;
    Writer w(body);
    w.u64(seed);
    w.u32(roster_.revision);
    for (const Member& m : members_)
        if (m.joined) send_engine(m.peer, kStart, body);
    SessionEvent e;
    e.kind = SessionEvent::Kind::kStarted;
    e.seed = seed;
    events_.push_back(std::move(e));
    return true;
}

uint64_t Session::rtt_us(uint8_t member) const {
    PeerId peer = kNoPeer;
    if (host_) {
        for (const Member& m : members_)
            if (m.id == member) peer = m.peer;
    } else if (member == kHostMember) {
        peer = host_peer_;
    }
    const PeerStats* st = peer == kNoPeer ? nullptr : endpoint_->stats(peer);
    return st ? st->rtt_us : 0;
}

Address Session::address_of(uint8_t member) const {
    PeerId peer = kNoPeer;
    if (host_) {
        for (const Member& m : members_)
            if (m.id == member) peer = m.peer;
    } else if (member == kHostMember) {
        peer = host_peer_;
    }
    return peer == kNoPeer ? Address{} : endpoint_->address(peer);
}

// who a guest counts as, for the limits per address; empty while the relay has not said it
Address Session::source_of(PeerId peer) const {
    const Address a = endpoint_->transport().source(endpoint_->address(peer));
    if (a.family == Address::Family::kIpv4 && a.bytes[0] == 127) return a;  // (this machine's own copies: each its own)
    return a.network();
}

Reason Session::refused(const Member& m, size_t players) const {
    if (!m.source.valid()) return Reason::kNone;
    for (const KeptOut& k : kept_out_)
        if (k.source == m.source && now_ < k.until) return Reason::kKicked;
    if (!listed_ || players == 0) return Reason::kNone;
    size_t others = 0;
    for (const Member& o : members_)
        if (o.joined && o.id != m.id && o.source == m.source) others += o.names.size();
    return others != 0 && others + players > (config_.max_players + 1u) / 2 ? Reason::kSessionFull : Reason::kNone;
}

// too many peers without a JOIN: the oldest of the address with the most of them goes, so one that only connects pushes out
// its own and not a player on the way in
void Session::trim_waiting(uint64_t now) {
    const Member* out = nullptr;
    size_t waiting = 0, most = 0;
    for (const Member& m : members_) {
        if (m.joined) continue;
        ++waiting;
        const size_t same = static_cast<size_t>(
            std::count_if(members_.begin(), members_.end(), [&](const Member& o) { return !o.joined && o.source == m.source; }));
        if (same > most) {
            most = same;
            out = &m;
        }
    }
    if (waiting <= kWaitingPlaces) return;
    const PeerId peer = out->peer;
    members_.erase(members_.begin() + (out - members_.data()));  // (now: the next event may be another connection)
    endpoint_->disconnect(peer, now, Reason::kSessionFull);
}

bool Session::kick(uint8_t member, bool keep_out) {
    if (!host_) return false;
    for (const Member& m : members_)
        if (m.id == member) {
            if (keep_out && m.source.valid()) {
                if (kept_out_.size() >= kMaxKeptOut) kept_out_.erase(kept_out_.begin());
                kept_out_.push_back({m.source, now_ + kKeptOutUs});
            }
            endpoint_->disconnect(m.peer, 0, Reason::kKicked);  // (the kDisconnected event removes it)
            return true;
        }
    return false;
}

bool Session::send(uint8_t to, Channel channel, uint32_t type, const void* data, size_t size) {
    if (ended_ || type < kFirstServiceMessageType || to == member_) return false;
    if (host_) {
        bool any = false;
        for (const Member& m : members_) {
            if (!m.joined || (to != kAllMembers && to != m.id)) continue;
            const bool ok = endpoint_->send(m.peer, channel, type, data, size);
            // The public result means at least one recipient accepted the send.
            // Report individual failures even when a broadcast succeeds elsewhere.
            if (!ok && channel == Channel::kReliable)
                std::fprintf(stderr, "[net] reliable enqueue failed to=%u type=%u bytes=%zu\n", m.id, type, size);
            any |= ok;
        }
        return any;
    }
    if (member_ == kNoMember) return false;
    if (to == kHostMember) return endpoint_->send(host_peer_, channel, type, data, size);
    // to another guest, or to all: through the host (which also takes it itself when to is kAllMembers)
    if (size + 6 > kMaxMessageSize) return false;
    std::vector<uint8_t> body;
    Writer w(body);
    w.u8(to);
    w.u8(static_cast<uint8_t>(channel));
    w.u32(type);
    w.bytes(data, size);
    return endpoint_->send(host_peer_, channel == Channel::kReliable ? Channel::kReliable : Channel::kUnreliable, kRelay,
                           body.data(), body.size());
}

bool Session::send_block(uint8_t to, uint32_t type, const void* data, size_t size) {
    if (ended_ || type < kFirstGameMessageType || to == member_ || to == kAllMembers) return false;
    if (host_) {
        for (const Member& m : members_)
            if (m.joined && m.id == to) return endpoint_->send_block(m.peer, type, data, size);
        return false;
    }
    if (member_ == kNoMember) return false;
    if (to == kHostMember) return endpoint_->send_block(host_peer_, type, data, size);
    // to another guest: through the host, as a block of its own (engine.session 3, both ends: can_relay_block)
    if (!can_relay_block() || size + 5 > kMaxBlockSize) return false;
    std::vector<uint8_t> body;
    body.reserve(size + 5);
    Writer w(body);
    w.u8(to);
    w.u32(type);
    w.bytes(data, size);
    return endpoint_->send_block(host_peer_, kRelayBlock, body.data(), body.size());
}

bool Session::can_relay_block() const {
    if (ended_ || host_ || member_ == kNoMember) return false;
    const Negotiation* n = endpoint_->negotiation(host_peer_);
    return n && n->version_of(kCapabilitySession) >= 3;
}

bool Session::state_pack_with(uint8_t member) const {
    if (ended_) return false;
    PeerId peer = host_peer_;
    if (host_) {
        peer = kNoPeer;
        for (const Member& m : members_)
            if (m.id == member) peer = m.peer;
    } else if (member_ == kNoMember) {
        return false;
    }
    if (peer == kNoPeer) return false;
    const Negotiation* n = endpoint_->negotiation(peer);
    return n && n->version_of(kCapabilityStatePack) >= 1;
}

void Session::leave(uint64_t now) {
    if (ended_) return;
    for (PeerId p : endpoint_->peers()) endpoint_->disconnect(p, now, host_ ? Reason::kSessionClosed : Reason::kRemoteClose);
    Event ev;
    while (endpoint_->poll(ev)) {
    }
    end(Reason::kLocalClose);
}

bool Session::poll(SessionEvent& out) {
    if (events_.empty()) return false;
    out = std::move(events_.front());
    events_.pop_front();
    return true;
}

// --- events ---

void Session::update(uint64_t now) {
    if (ended_) return;
    now_ = now;
    endpoint_->update(now);
    Event e;
    while (endpoint_->poll(e)) {
        switch (e.kind) {
            case Event::Kind::kConnected:
                if (host_) {
                    // (joining a running game: only drop-in, when this machine, the joiner and every member agreed it)
                    if (roster_.phase != Roster::Phase::kLobby && !drop_in_ok(e.peer)) {
                        endpoint_->disconnect(e.peer, now, Reason::kSessionRunning);
                        break;
                    }
                    Member m;
                    m.peer = e.peer;
                    m.since = now;
                    m.source = source_of(e.peer);
                    if (const Reason no = refused(m, 0); no != Reason::kNone) {
                        endpoint_->disconnect(e.peer, now, no);
                        break;
                    }
                    // the lowest free member number
                    for (uint8_t id = 1; id < kNoMember - 1; ++id) {
                        bool taken = false;
                        for (const Member& o : members_) taken = taken || o.id == id;
                        if (!taken) {
                            m.id = id;
                            break;
                        }
                    }
                    members_.push_back(std::move(m));
                    trim_waiting(now);
                } else if (e.peer == host_peer_) {
                    std::vector<uint8_t> body;
                    Writer w(body);
                    write_players(w, config_.local_names, config_.local_looks);
                    send_engine(host_peer_, kJoin, body);
                }
                break;
            case Event::Kind::kDisconnected:
                if (host_) {
                    auto it = std::find_if(members_.begin(), members_.end(), [&](auto& m) { return m.peer == e.peer; });
                    if (it == members_.end()) break;
                    const bool joined = it->joined;
                    const uint8_t id = it->id;
                    members_.erase(it);
                    if (joined) {
                        SessionEvent le;
                        le.kind = SessionEvent::Kind::kMemberLeft;
                        le.member = id;
                        le.reason = e.reason;
                        le.detail = e.detail;
                        events_.push_back(std::move(le));
                        rebuild_roster();
                        broadcast_roster();
                    }
                } else if (e.peer == host_peer_) {
                    end(e.reason, e.detail);
                }
                break;
            case Event::Kind::kMessage: on_message(e); break;
            case Event::Kind::kServerFound: break;
        }
        if (ended_) return;
    }
    std::vector<std::pair<PeerId, Reason>> out;  // (closed outside the loop: disconnect() comes back as an event, which forgets the member)
    for (Member& m : members_) {
        if (!m.joined && now - m.since > kJoinWithinUs) {
            out.emplace_back(m.peer, Reason::kRemoteClose);
        } else if (!m.source.valid()) {  // (a relay says it a moment after the first datagram)
            m.source = source_of(m.peer);
            if (const Reason no = refused(m, m.joined ? m.names.size() : 0); no != Reason::kNone) out.emplace_back(m.peer, no);
        }
    }
    for (const auto& [peer, why] : out) endpoint_->disconnect(peer, now, why);
    endpoint_->send_now(now);  // (what the host passed on between two guests: not a frame later)
}

void Session::on_message(const Event& e) {
    if (host_) {
        if (Member* m = member_by_peer(e.peer)) host_message(*m, e);
    } else if (e.peer == host_peer_) {
        guest_message(e);
    }
}

void Session::host_message(Member& m, const Event& e) {
    Reader r(e.data.data(), e.data.size());
    if (e.type >= kFirstServiceMessageType) {
        if (!m.joined) return;
        SessionEvent g;
        g.kind = SessionEvent::Kind::kMessage;
        g.member = m.id;
        g.channel = e.channel;
        g.type = e.type;
        g.data = e.data;
        events_.push_back(std::move(g));
        return;
    }
    switch (e.type) {
        case kJoin: {
            if (m.joined) return;
            std::vector<std::string> names, looks;
            const bool good = read_players(r, names, looks);
            const size_t count = names.size();
            if (!good) {
                endpoint_->disconnect(m.peer, 0);
                return;
            }
            if (roster_.players.size() + count > config_.max_players) {
                endpoint_->disconnect(m.peer, 0, Reason::kSessionFull);  // (full: the guest is told so)
                return;
            }
            if (!m.source.valid()) m.source = source_of(m.peer);
            if (const Reason no = refused(m, count); no != Reason::kNone) {
                endpoint_->disconnect(m.peer, 0, no);
                return;
            }
            const bool running = roster_.phase == Roster::Phase::kRunning;
            if (running && !drop_in_ok(m.peer)) {  // (a member without drop-in came in meanwhile)
                endpoint_->disconnect(m.peer, 0, Reason::kSessionRunning);
                return;
            }
            m.joined = true;
            m.ready = running;
            m.names = std::move(names);
            m.looks = std::move(looks);
            std::vector<uint8_t> body{m.id};
            send_engine(m.peer, kWelcome, body);
            rebuild_roster();
            broadcast_roster();
            if (running) {  // drop-in: the start, to the newcomer alone (u8 1: the game is running), after the table
                std::vector<uint8_t> start;
                Writer w(start);
                w.u64(seed_);
                w.u32(roster_.revision);
                w.u8(1);
                send_engine(m.peer, kStart, start);
                SessionEvent je;
                je.kind = SessionEvent::Kind::kMemberJoined;
                je.member = m.id;
                events_.push_back(std::move(je));
            }
            break;
        }
        case kPlayers: {
            std::vector<std::string> names, looks;
            const bool good = read_players(r, names, looks);
            const size_t count = names.size();
            if (!good || !m.joined || roster_.phase != Roster::Phase::kLobby) return;
            size_t others = 0;
            for (const SessionPlayer& p : roster_.players) others += p.member != m.id ? 1 : 0;
            if (others + count > config_.max_players) return;  // (does not fit: the guest sees no change)
            if (refused(m, count) == Reason::kSessionFull) return;
            m.names = std::move(names);
            m.looks = std::move(looks);
            m.ready = false;
            rebuild_roster();
            broadcast_roster();
            break;
        }
        case kLooks: {
            const uint8_t count = r.u8();
            std::vector<std::string> looks;
            for (uint8_t i = 0; i < count && r.ok(); ++i) looks.push_back(r.str(kMaxLookSize));
            if (!r.ok() || !m.joined) return;
            m.looks = std::move(looks);
            rebuild_roster();
            broadcast_roster();
            break;
        }
        case kReady: {
            const uint8_t ready = r.u8();
            if (!r.ok() || !m.joined || roster_.phase != Roster::Phase::kLobby) return;
            m.ready = ready != 0;
            rebuild_roster();
            broadcast_roster();
            break;
        }
        case kRelay: {
            const uint8_t to = r.u8();
            const uint8_t channel = r.u8();
            const uint32_t type = r.u32();
            if (!r.ok() || !m.joined || type < kFirstServiceMessageType || channel > 2) return;
            const uint8_t* payload = r.cursor();
            const size_t size = r.left();
            if (to == kAllMembers || to == kHostMember) {
                SessionEvent g;
                g.kind = SessionEvent::Kind::kMessage;
                g.member = m.id;
                g.channel = static_cast<Channel>(channel);
                g.type = type;
                g.data.assign(payload, payload + size);
                events_.push_back(std::move(g));
            }
            std::vector<uint8_t> body;
            Writer w(body);
            w.u8(m.id);
            w.u32(type);
            w.bytes(payload, size);
            for (const Member& o : members_) {
                if (!o.joined || o.id == m.id || (to != kAllMembers && to != o.id)) continue;
                if (!endpoint_->send(o.peer, e.channel, kRelayed, body.data(), body.size()) && e.channel == Channel::kReliable)
                    std::fprintf(stderr, "[net] relay enqueue failed from=%u to=%u type=%u bytes=%zu\n", m.id, o.id, type, size);
            }
            break;
        }
        case kRelayBlock: {
            // (a guest's block for another guest: passed on as a block, to a guest that speaks engine.session 3; one that
            // does not would not know kRelayedBlock, and its sender was told so by can_relay_block only for the host)
            const uint8_t to = r.u8();
            const uint32_t type = r.u32();
            if (!r.ok() || !m.joined || type < kFirstGameMessageType || to == m.id || to == kHostMember || to >= kAllMembers) return;
            std::vector<uint8_t> body;
            body.reserve(r.left() + 5);
            Writer w(body);
            w.u8(m.id);
            w.u32(type);
            w.bytes(r.cursor(), r.left());
            for (const Member& o : members_) {
                if (!o.joined || o.id != to) continue;
                const Negotiation* n = endpoint_->negotiation(o.peer);
                if (!n || n->version_of(kCapabilitySession) < 3 || !endpoint_->send_block(o.peer, kRelayedBlock, body.data(), body.size()))
                    std::fprintf(stderr, "[net] block relay failed from=%u to=%u type=%u bytes=%zu\n", m.id, o.id, type, body.size());
            }
            break;
        }
        default: break;  // (a guest has no business sending the host's types)
    }
}

void Session::guest_message(const Event& e) {
    Reader r(e.data.data(), e.data.size());
    SessionEvent g;
    if (e.type >= kFirstServiceMessageType) {
        if (member_ == kNoMember) return;
        g.kind = SessionEvent::Kind::kMessage;
        g.member = kHostMember;
        g.channel = e.channel;
        g.type = e.type;
        g.data = e.data;
        events_.push_back(std::move(g));
        return;
    }
    switch (e.type) {
        case kWelcome: {
            const uint8_t id = r.u8();
            if (!r.ok() || member_ != kNoMember || id == kHostMember || id >= kAllMembers) return;
            member_ = id;
            g.kind = SessionEvent::Kind::kJoined;
            g.member = id;
            events_.push_back(std::move(g));
            if (ready_) set_ready(true);  // (asked before the welcome)
            break;
        }
        case kState: {
            Roster next;
            if (!read_roster(r, next) || next.revision <= roster_.revision) return;
            roster_ = std::move(next);
            g.kind = SessionEvent::Kind::kRosterChanged;
            events_.push_back(std::move(g));
            break;
        }
        case kStart: {
            const uint64_t seed = r.u64();
            const uint32_t revision = r.u32();
            if (!r.ok() || revision != roster_.revision) return;  // (the table comes before the start: same order)
            if (r.left() >= 1 && r.u8() == 1) joined_running_ = true;  // (drop-in: the game was running already)
            seed_ = seed;
            g.kind = SessionEvent::Kind::kStarted;
            g.seed = seed;
            events_.push_back(std::move(g));
            break;
        }
        case kRelayedBlock: {
            const uint8_t from = r.u8();
            const uint32_t type = r.u32();
            if (!r.ok() || member_ == kNoMember || type < kFirstGameMessageType) return;
            g.kind = SessionEvent::Kind::kMessage;
            g.member = from;
            g.channel = Channel::kReliable;
            g.type = type;
            g.data.assign(r.cursor(), r.cursor() + r.left());
            events_.push_back(std::move(g));
            break;
        }
        case kRelayed: {
            const uint8_t from = r.u8();
            const uint32_t type = r.u32();
            if (!r.ok() || member_ == kNoMember || type < kFirstServiceMessageType) return;
            g.kind = SessionEvent::Kind::kMessage;
            g.member = from;
            g.channel = e.channel;
            g.type = type;
            g.data.assign(r.cursor(), r.cursor() + r.left());
            events_.push_back(std::move(g));
            break;
        }
        default: break;
    }
}

}  // namespace rac::net
