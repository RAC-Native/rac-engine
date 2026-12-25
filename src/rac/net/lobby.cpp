// rac::net's lobby model (lobby.h).
#include "lobby.h"

#include <algorithm>

namespace rac::net {

namespace {
// the session settings: the lobby's options first, then the game's (online-ui.md section 5)
constexpr uint8_t kEnvelopeVersion = 1;
enum : uint8_t { kFlagHostCanPause = 1 };

std::vector<uint8_t> no_settings;
}  // namespace

LobbyModel::LobbyModel(LobbyConfig config) : config_(std::move(config)) {
    if (!config_.open)
        config_.open = [](uint16_t port) -> std::unique_ptr<Transport> {
            // dual stack; IPv4 alone where the system has no IPv6 (a container, a kernel without it)
            if (auto t = UdpTransport::open(port, true)) return t;
            return UdpTransport::open(port, false);
        };
    if (!config_.at_home) config_.at_home = UdpTransport::at_home;
    if (!config_.resolve) config_.resolve = UdpTransport::resolve;
    if (config_.lan_broadcast.family == Address::Family::kNone) config_.lan_broadcast = UdpTransport::broadcast(config_.host_port);
}

LobbyModel::~LobbyModel() = default;

void LobbyModel::reset() {
    if (session_ && !session_->ended() && state_ != LobbyState::kEnded) session_->leave(0);
    session_.reset();
    pending_.reset();
    relay_t_ = nullptr;
    to_internet_ = false;
    host_relay_.clear();
    relay_problem_.clear();
    rows_.clear();
    events_.clear();
    end_ = {};
    state_ = LobbyState::kIdle;
    ++revision_;
}

void LobbyModel::finish(LobbyEnd::Why why, Reason reason, std::string detail) {
    end_.why = why;
    end_.reason = reason;
    end_.detail = std::move(detail);
    state_ = LobbyState::kEnded;
    ++revision_;
}

SessionConfig LobbyModel::session_config(std::vector<std::string> names, const std::optional<HostKey>& key) const {
    SessionConfig c;
    c.endpoint.hello = config_.hello;
    c.endpoint.seed = config_.seed;
    c.endpoint.host_key = key;
    c.endpoint.vet = config_.vet;
    c.local_names = std::move(names);
    c.local_looks = config_.local_looks;
    c.drop_in = config_.drop_in;
    return c;
}

std::vector<uint8_t> LobbyModel::envelope(const std::vector<uint8_t>& game, bool pause) const {
    std::vector<uint8_t> s{kEnvelopeVersion, static_cast<uint8_t>(pause ? kFlagHostCanPause : 0)};
    s.insert(s.end(), game.begin(), game.end());
    return s;
}

void LobbyModel::set_paths(RelayTransport& t, const Address& local) {
    t.set_punching(config_.punching);
    t.set_strangers(config_.by_address);
    local_ = local;
    if (config_.port_mapping) map_port(t);
}

void LobbyModel::map_port(RelayTransport& t) const {
    if (!config_.punching) return;
    if (config_.open_port)
        t.set_port_mapping([open = config_.open_port, port = local_.port] { return open(port); });
    else if (local_.family == Address::Family::kIpv4 || local_.family == Address::Family::kIpv6)
        t.set_port_mapping([port = local_.port] {
            PortMapConfig c;
            c.port = port;
            return open_port_mapper(c);
        });
}

void LobbyModel::set_by_address(bool on) {
    config_.by_address = on;
    if (relay_t_) relay_t_->set_strangers(on);
}

void LobbyModel::set_port_mapping(bool on) {
    if (on == config_.port_mapping) return;
    config_.port_mapping = on;
    if (!relay_t_ || (!session_ && !pending_)) return;
    if (on) map_port(*relay_t_);
    else relay_t_->set_port_mapping({});
}

bool LobbyModel::host(const HostOptions& o, uint64_t now) {
#if defined(__WIIU__)
    // (docs/online.md 9.32: the Wii U has no system random source, crypto.cpp: it hosts on the LAN and by address only, never a
    // relay's room - nor so on the online list, which lists only games with a relay's code. Internet games are a PC's to host)
    if (o.relay) {
        HostOptions lan_only = o;
        lan_only.relay = false;
        return host(lan_only, now);
    }
#endif
    (void)now;
    if (state_ != LobbyState::kIdle && state_ != LobbyState::kEnded) return false;
    reset();
    std::unique_ptr<Transport> t = config_.open(o.lan ? config_.host_port : 0);
    if (!t) {
        finish(LobbyEnd::Why::kCannotOpen, Reason::kNone, "port " + std::to_string(o.lan ? config_.host_port : 0));
        return true;
    }
    const std::string relay = config_.relay.empty() ? config_.default_relay : config_.relay;
    if (o.relay && !relay.empty()) {
        std::string err;
        const Address at = config_.resolve(relay, kDefaultRelayPort, &err);
        if (at.family == Address::Family::kNone) {
            relay_problem_ = err.empty() ? "cannot resolve " + relay : err;
        } else {
            const Address local = t->local_address();
            auto r = RelayTransport::host(std::move(t), at, config_.seed);
            set_paths(*r, local);
            relay_t_ = r.get();
            t = std::move(r);
            host_relay_ = relay;
        }
    } else if (o.relay) {
        relay_problem_ = "no relay set";
    }
    if (!o.lan && !relay_t_) {
        finish(LobbyEnd::Why::kNoRelay, Reason::kNone, relay_problem_);
        return true;
    }
    SessionConfig sc = session_config(o.local_names);
    sc.max_players = o.max_players;
    sc.endpoint.discoverable = o.lan;
    // (the relay's players, punched ones too, come as relay addresses: only a datagram straight to the socket is asked about)
    sc.endpoint.hear = [this](const Address& from) {
        return from.family == Address::Family::kRelay || config_.by_address || config_.at_home(from);
    };
    sc.endpoint.info.assign(o.name.begin(), o.name.begin() + static_cast<std::ptrdiff_t>(std::min(o.name.size(), kMaxInfoSize)));
    session_ = Session::host(std::move(t), sc);
    if (!session_->valid()) {
        finish(LobbyEnd::Why::kSession, Reason::kNone, session_->error());
        return true;
    }
    session_->set_settings(envelope(o.game_settings, o.host_can_pause));
    state_ = relay_t_ ? LobbyState::kOpening : LobbyState::kHosting;
    rebuild_rows();
    ++revision_;
    return true;
}

bool LobbyModel::join_code(std::string_view text, std::vector<std::string> names, uint64_t now) {
    (void)now;
    if (state_ != LobbyState::kIdle && state_ != LobbyState::kEnded) return false;
    reset();
    SessionCode c;
    if (!parse_code(text, c)) {
        finish(LobbyEnd::Why::kBadCode);
        return true;
    }
    if (c.version != kCodeVersion) {
        finish(LobbyEnd::Why::kNewerCode, Reason::kNone, "code format " + std::to_string(c.version));
        return true;
    }
    const std::string relay = c.relay.empty() ? config_.default_relay : c.relay;
    if (relay.empty()) {
        finish(LobbyEnd::Why::kNoRelay);
        return true;
    }
    std::string err;
    const Address at = config_.resolve(relay, kDefaultRelayPort, &err);
    if (at.family == Address::Family::kNone) {
        finish(LobbyEnd::Why::kRelayUnreachable, Reason::kNone, err);
        return true;
    }
    std::unique_ptr<Transport> t = config_.open(0);
    if (!t) {
        finish(LobbyEnd::Why::kCannotOpen);
        return true;
    }
    const Address local = t->local_address();
    pending_ = RelayTransport::join(std::move(t), at, c.session, config_.seed);
    set_paths(*pending_, local);
    relay_t_ = pending_.get();
    pending_names_ = std::move(names);
    pending_key_ = c.key;
    state_ = LobbyState::kFinding;
    ++revision_;
    return true;
}

bool LobbyModel::join_address(const Address& at, std::vector<std::string> names, uint64_t now, const std::optional<HostKey>& key) {
    if (state_ != LobbyState::kIdle && state_ != LobbyState::kEnded) return false;
    reset();
    std::unique_ptr<Transport> t = config_.open(0);
    if (!t) {
        finish(LobbyEnd::Why::kCannotOpen);
        return true;
    }
    to_internet_ = !config_.at_home(at);
    session_ = Session::join(std::move(t), session_config(std::move(names), key), at, now);
    if (!session_->valid()) {
        finish(LobbyEnd::Why::kSession, Reason::kNone, session_->error());
        return true;
    }
    state_ = LobbyState::kConnecting;
    ++revision_;
    return true;
}

bool LobbyModel::join_lan(const LanServer& s, std::vector<std::string> names, uint64_t now) {
    if (!s.compatible || s.full()) return false;
    return join_address(s.address, std::move(names), now);
}

void LobbyModel::browse_lan(bool on) {
    if (!on) {
        lan_.reset();
        ++revision_;
        return;
    }
    if (lan_) return;
    std::unique_ptr<Transport> t = config_.open(0);
    if (!t) return;
    LanBrowserConfig bc;
    bc.hello = config_.hello;
    bc.seed = config_.seed;
    lan_ = std::make_unique<LanBrowser>(std::move(t), config_.lan_broadcast, bc);
    lan_revision_ = 0;
}

const std::vector<LanServer>& LobbyModel::lan() const {
    static const std::vector<LanServer> none;
    return lan_ ? lan_->servers() : none;
}

bool LobbyModel::set_ready(bool ready) {
    if (!session_ || (state_ != LobbyState::kHosting && state_ != LobbyState::kOpening && state_ != LobbyState::kLobby))
        return false;
    session_->set_ready(ready);
    return true;
}

bool LobbyModel::can_change_local_players() const {
    return session_ && (state_ == LobbyState::kHosting || state_ == LobbyState::kOpening || state_ == LobbyState::kLobby) &&
           session_->can_change_local_players();
}

bool LobbyModel::set_local_players(std::vector<std::string> names) {
    if (!can_change_local_players() || !session_->set_local_players(std::move(names))) return false;
    ++revision_;
    return true;
}

std::vector<std::string> LobbyModel::local_players() const {
    std::vector<std::string> r;
    if (!session_ || session_->member() == kNoMember) return r;
    for (const SessionPlayer* p : session_->roster().of_member(session_->member())) r.push_back(p->name);
    return r;
}

std::vector<uint8_t> LobbyModel::game_settings() const {
    if (!session_) return {};
    const std::vector<uint8_t>& s = session_->roster().settings;
    if (s.size() < 2 || s[0] != kEnvelopeVersion) return s;  // (not the lobby's envelope: the game's alone)
    return std::vector<uint8_t>(s.begin() + 2, s.end());
}

bool LobbyModel::host_can_pause() const {
    if (!session_) return true;
    const std::vector<uint8_t>& s = session_->roster().settings;
    return s.size() >= 2 && s[0] == kEnvelopeVersion ? (s[1] & kFlagHostCanPause) != 0 : true;
}

bool LobbyModel::set_game_settings(const std::vector<uint8_t>& settings) {
    return is_host() && session_->set_settings(envelope(settings, host_can_pause()));
}

bool LobbyModel::set_host_can_pause(bool on) { return is_host() && session_->set_settings(envelope(game_settings(), on)); }

bool LobbyModel::start(uint64_t seed) {
    if (!is_host() || (state_ != LobbyState::kHosting && state_ != LobbyState::kOpening)) return false;
    if (!session_->start(seed)) return false;
    state_ = LobbyState::kRunning;
    ++revision_;
    return true;
}

std::vector<LobbyRow> LobbyModel::not_ready() const {
    std::vector<LobbyRow> r;
    if (!session_) return r;
    for (const SessionPlayer& p : session_->roster().players) {  // (the table itself: rows_ is the last update's)
        if (p.ready || p.member == kHostMember) continue;
        LobbyRow row;
        row.name = p.name;
        row.slot = p.slot;
        row.member = p.member;
        row.local = p.member == session_->member();
        r.push_back(std::move(row));
    }
    return r;
}

bool LobbyModel::start_now(uint64_t seed) {
    if (!is_host() || (state_ != LobbyState::kHosting && state_ != LobbyState::kOpening) || !not_ready().empty()) return false;
    session_->set_ready(true);
    return start(seed);
}

bool LobbyModel::kick(uint8_t member) { return is_host() && member != kHostMember && session_->kick(member, true); }

void LobbyModel::leave(uint64_t now) {
    if (session_ && !session_->ended()) session_->leave(now);
    if (state_ != LobbyState::kIdle && state_ != LobbyState::kEnded) finish(LobbyEnd::Why::kLeft, Reason::kLocalClose);
}

bool LobbyModel::poll(SessionEvent& out) {
    if (events_.empty()) return false;
    out = std::move(events_.front());
    events_.pop_front();
    return true;
}

bool LobbyModel::poll_log(std::string& line) {
    RelayTransport::PathReport r;
    if (!relay_t_ || !session_ || !relay_t_->poll_path(r)) return false;
    std::string who = "a player";
    for (const SessionPlayer& p : session_->roster().players)
        if (p.member != session_->member() && session_->address_of(p.member) == r.peer) {
            who = p.name;
            break;
        }
    line = who + ": " + (r.direct ? "direct" : "relayed") + " (" + r.why + ")";
    return true;
}

std::string LobbyModel::code() const {
    if (!is_host() || !relay_t_ || !relay_t_->ready()) return {};
    return format_code(relay_t_->code(), host_relay_ == config_.default_relay ? std::string() : host_relay_);
}

std::string LobbyModel::full_code() const {
    if (!is_host() || !relay_t_ || !relay_t_->ready()) return {};
    const HostKey key = session_->endpoint().host_key();
    return format_code(relay_t_->code(), host_relay_, &key);
}

std::optional<HostKey> LobbyModel::host_key() const {
    if (!is_host()) return std::nullopt;
    return session_->endpoint().host_key();
}

void LobbyModel::update(uint64_t now) {
    if (lan_) {
        lan_->update(now);
        if (lan_->revision() != lan_revision_) {
            lan_revision_ = lan_->revision();
            ++revision_;
        }
    }
    if (state_ == LobbyState::kFinding) {
        pending_->poll(now);
        if (pending_->ready()) {
            const Address host = pending_->host_address();
            session_ = Session::join(std::move(pending_), session_config(pending_names_, pending_key_), host, now);
            state_ = LobbyState::kConnecting;
            ++revision_;
        } else if (pending_->failed()) {
            const bool refused = pending_->refused();
            pending_.reset();
            relay_t_ = nullptr;
            finish(refused ? LobbyEnd::Why::kNoSuchCode : LobbyEnd::Why::kRelayUnreachable);
        }
        return;
    }
    if (!session_ || state_ == LobbyState::kEnded || state_ == LobbyState::kIdle) return;
    if (state_ != LobbyState::kRunning) {
        session_->update(now);
        SessionEvent e;
        while (session_->poll(e)) {
            switch (e.kind) {
                case SessionEvent::Kind::kJoined:
                    state_ = LobbyState::kLobby;
                    break;
                case SessionEvent::Kind::kStarted:
                    state_ = LobbyState::kRunning;
                    events_.push_back(e);
                    break;
                case SessionEvent::Kind::kEnded:
                    if (state_ == LobbyState::kConnecting && to_internet_ && e.reason == Reason::kTimeout && e.detail.rfind("heard ", 0) == 0) {
                        finish(LobbyEnd::Why::kSession, e.reason, "no answer at that address: ask the host for the game's code");
                        end_.ask_for_code = true;
                        return;
                    }
                    finish(e.reason == Reason::kLocalClose ? LobbyEnd::Why::kLeft : LobbyEnd::Why::kSession, e.reason, e.detail);
                    return;
                case SessionEvent::Kind::kRosterChanged: break;
                default: events_.push_back(std::move(e)); break;
            }
            ++revision_;
        }
        if (state_ == LobbyState::kOpening) {
            if (relay_t_->ready()) {
                state_ = LobbyState::kHosting;
                ++revision_;
            } else if (relay_t_->failed()) {  // (the LAN still works: the host keeps its lobby, the menu says why)
                relay_problem_ = "the relay did not answer";
                state_ = LobbyState::kHosting;
                ++revision_;
            }
        }
    }
    rebuild_rows();
}

void LobbyModel::rebuild_rows() {
    std::vector<LobbyRow> rows;
    if (session_) {
        const uint8_t me = session_->member();
        for (const SessionPlayer& p : session_->roster().players) {
            LobbyRow r;
            r.name = p.name;
            r.look = p.look;
            r.slot = p.slot;
            r.member = p.member;
            r.local = p.member == me;
            r.ready = p.ready;
            r.host = p.member == kHostMember;
            if (!r.local) {
                r.ping_ms = static_cast<uint32_t>(session_->rtt_us(p.member) / 1000);
                const Address a = session_->address_of(p.member);
                r.direct = a.family != Address::Family::kRelay || (relay_t_ && relay_t_->direct(a));
            }
            rows.push_back(std::move(r));
        }
    }
    auto same = [](const LobbyRow& a, const LobbyRow& b) {
        return a.name == b.name && a.look == b.look && a.slot == b.slot && a.member == b.member && a.local == b.local && a.ready == b.ready &&
               a.host == b.host && a.ping_ms / 5 == b.ping_ms / 5 && a.direct == b.direct;  // (ping: in 5 ms steps)
    };
    if (rows.size() != rows_.size() || !std::equal(rows.begin(), rows.end(), rows_.begin(), same)) ++revision_;
    rows_ = std::move(rows);
}

}  // namespace rac::net
