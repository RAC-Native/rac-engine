#pragma once
// rac/net/lobby.h - the lobby's model (docs/online-ui.md section 5): what a game's Multiplayer menus show and do, with no
// drawing. Host (on the LAN, through a relay with a code, or both on one socket), join with a code, an address or a LAN
// row, the player rows (ready, ping, direct or relayed), the session settings with the lobby's own options, start, kick,
// leave, and why it ended. Each game draws it with its own menus; once the game starts it takes session() for Lockstep or
// Rollback.
//
//   LobbyModel lobby(config);
//   menu actions: lobby.host(opts, now) / lobby.join_code("K7QM-2XA", {"Ratchet"}, now) / lobby.browse_lan(true) ...
//   each frame:   lobby.update(now); if (lobby.revision() != drawn) redraw(lobby);
//   once state() is kRunning: Lockstep ls(*lobby.session(), ...); the game drives the session from then on
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "code.h"
#include "lan.h"
#include "relay.h"
#include "session.h"

namespace rac::net {

struct LobbyConfig {
    Hello hello;                 // the game's: game_id, build, its required capabilities (sim:<id>, engine.lockstep ...)
    std::string default_relay;   // the build's relay, "host[:port]" (a code without "@relay" means this one); empty: none
    std::string relay;           // the player's choice for hosting (Multiplayer > Settings); empty: default_relay
    uint16_t host_port = kDefaultHostPort;  // where a host listens on the LAN, and where the LAN list asks
    // the platform's: a UDP socket on a port (0: any), a name to an address, the LAN's broadcast address. Defaults:
    // UdpTransport::open (dual stack, else IPv4 alone), UdpTransport::resolve, UdpTransport::broadcast(host_port)
    std::function<std::unique_ptr<Transport>(uint16_t port)> open;
    std::function<Address(const std::string& text, uint16_t default_port, std::string* error)> resolve;
    Address lan_broadcast;
    uint64_t seed = 0;  // tests only (predictable keys and codes)
    std::vector<std::string> local_looks;  // this machine's players' looks (SessionConfig::local_looks)
    bool drop_in = false;  // the sessions offer engine.drop_in (SessionConfig::drop_in: join, or host, a running game)
    // the game's check of the other side's Hello, both ways (EndpointConfig::vet): empty fine, else the refusal's detail
    std::function<std::string(const Hello& theirs)> vet;
    // a host's choice, the player's to make (online.md 9.34): whoever is on the internet may join by its address, without a
    // code. false: such a datagram gets no answer; codes, the online list and the home network work the same
    bool by_address = false;
    std::function<bool(const Address&)> at_home;  // the platform's: is it on the home network. Default: UdpTransport::at_home
    bool punching = true;  // through a relay, hole punching for a direct path (relay.h; online.md 9.15). false: relayed only
    // with punching: this machine's game port opened on the player's router when it can be (portmap.h; online.md 9.33).
    // The player's choice, off until made: the router of a home is not opened without asking
    bool port_mapping = false;
    std::function<std::unique_ptr<PortMapper>(uint16_t port)> open_port;  // empty: open_port_mapper, over UDP only
};

struct HostOptions {
    std::vector<std::string> local_names;  // this machine's players (one at least)
    std::string name;                      // the game's name on the LAN list
    uint8_t max_players = 4;
    bool lan = true;                       // reachable on the LAN at host_port
    bool relay = true;                     // and with a code through the relay
    bool host_can_pause = true;            // a lobby option (the user's choice, 2026-12-10: on by default, reversible)
    std::vector<uint8_t> game_settings;    // the game's own (mode, map ...)
};

enum class LobbyState { kIdle, kOpening, kHosting, kFinding, kConnecting, kLobby, kRunning, kEnded };

struct LobbyEnd {
    enum class Why {
        kNone,
        kLeft,             // this machine left
        kSession,          // the session ended: reason (protocol.h: kKicked, kSessionFull, kSessionClosed, kVersion ...)
        kBadCode,          // not a code
        kNewerCode,        // a code of a later format (a newer build made it)
        kNoRelay,          // no relay to use (none set, and none in the code)
        kRelayUnreachable, // the relay's name did not resolve, or it did not answer
        kNoSuchCode,       // the relay knows no session with this code (ended, or a typo)
        kCannotOpen,       // no socket (the host port taken?)
    };
    Why why = Why::kNone;
    Reason reason = Reason::kNone;
    std::string detail;
    // joining an address on the internet, and nothing answered (reason kTimeout): the host may take codes only (its
    // by_address), or not be there. The menu can say "ask the host for the code"
    bool ask_for_code = false;
};

struct LobbyRow {
    std::string name;
    std::string look;  // (SessionPlayer::look)
    uint8_t slot = 0, member = kNoMember;
    bool local = false, ready = false, host = false;
    uint32_t ping_ms = 0;  // 0: unknown (a guest sees only the host's)
    bool direct = true;    // false: through the relay
};

class LobbyModel {
public:
    explicit LobbyModel(LobbyConfig config);
    ~LobbyModel();

    // actions (false: not now, e.g. already in a lobby; a failure later shows as state() kEnded and end())
    bool host(const HostOptions& options, uint64_t now_us);
    bool join_code(std::string_view code, std::vector<std::string> local_names, uint64_t now_us);
    // key: the host's, when it is known (a network directory's games have it): nobody else is accepted
    bool join_address(const Address& at, std::vector<std::string> local_names, uint64_t now_us,
                      const std::optional<HostKey>& key = std::nullopt);
    bool join_lan(const LanServer& server, std::vector<std::string> local_names, uint64_t now_us);
    void browse_lan(bool on);
    bool set_ready(bool ready);
    // this machine's players, in the lobby (Session::set_local_players): "press Start on another controller to join"
    bool set_local_players(std::vector<std::string> names);
    bool can_change_local_players() const;
    std::vector<std::string> local_players() const;  // this machine's, by local index, as the table has them
    bool set_game_settings(const std::vector<uint8_t>& settings);  // host, in the lobby
    bool set_host_can_pause(bool on);                              // host, in the lobby
    bool start(uint64_t seed);                                     // host, everyone ready
    // host: the same from a lobby with a Start of its own: choosing it is the host's readiness. false: a guest is not ready
    // (not_ready()), and nothing changed
    bool start_now(uint64_t seed);
    // the guests whose readiness a start still waits for, one row per player
    std::vector<LobbyRow> not_ready() const;
    bool kick(uint8_t member);                                     // host; the player does not come back at once (Session::kick)
    void leave(uint64_t now_us);
    // the relay to host with from now on ("host[:port]", empty: the default): a network directory's (directory.h)
    void set_relay(std::string relay) { config_.relay = std::move(relay); }
    // LobbyConfig::by_address from now on, for the game being hosted too (who is in stays in)
    void set_by_address(bool on);
    void reset();  // back to kIdle (after kEnded, to the Multiplayer menu)

    // until kRunning: the session's update and events (game messages and departures come out of poll); after, rows only
    void update(uint64_t now_us);
    bool poll(SessionEvent& out);
    // a line each time the way to a player through the relay's session changes: direct or relayed, and why (running too)
    bool poll_log(std::string& line);
    // LobbyConfig::port_mapping, changed while playing too: off closes the port at once, on asks for it
    void set_port_mapping(bool on);

    LobbyState state() const { return state_; }
    const LobbyEnd& end() const { return end_; }
    bool is_host() const { return session_ && session_->is_host(); }
    std::string code() const;                    // the host's, formatted ("" until the relay answers, or without one)
    // the same, always with its relay and this host's key: to copy and paste, and for a network directory. Who joins with it
    // is sure to reach this host; with code() alone, as sure as the relay is honest
    std::string full_code() const;
    std::optional<HostKey> host_key() const;     // the host's own
    const std::string& relay_problem() const { return relay_problem_; }  // a host's relay that failed (the LAN still works)
    const std::vector<LobbyRow>& rows() const { return rows_; }
    const std::vector<LanServer>& lan() const;
    std::vector<uint8_t> game_settings() const;
    bool host_can_pause() const;
    uint64_t revision() const { return revision_; }  // changes when anything above does
    Session* session() { return session_.get(); }

private:
    void finish(LobbyEnd::Why why, Reason reason = Reason::kNone, std::string detail = {});
    void rebuild_rows();
    void set_paths(RelayTransport& t, const Address& local);
    void map_port(RelayTransport& t) const;
    Address local_;  // the session's socket
    SessionConfig session_config(std::vector<std::string> names, const std::optional<HostKey>& key = std::nullopt) const;
    std::vector<uint8_t> envelope(const std::vector<uint8_t>& game, bool pause) const;

    LobbyConfig config_;
    LobbyState state_ = LobbyState::kIdle;
    LobbyEnd end_;
    std::unique_ptr<Session> session_;
    RelayTransport* relay_t_ = nullptr;               // the session's transport when relayed (owned by it, or by pending_)
    std::unique_ptr<RelayTransport> pending_;         // a joiner's, until the relay answers
    std::vector<std::string> pending_names_;
    std::optional<HostKey> pending_key_;
    bool to_internet_ = false;                        // joining an address that is not on the home network
    std::string host_relay_;                          // the relay a host registered with
    std::string relay_problem_;
    std::unique_ptr<LanBrowser> lan_;
    uint64_t lan_revision_ = 0;
    std::vector<LobbyRow> rows_;
    std::deque<SessionEvent> events_;
    uint64_t revision_ = 1;
};

}  // namespace rac::net
