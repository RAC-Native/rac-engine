#pragma once
// rac/net/session.h - a game session on rac::net (docs/online.md section 9.9): one host, guests that join it, the player
// table, the lobby (ready, the game's settings), the start, and the game's messages between members.
//
// Star-shaped: every guest is connected to the host only, and the host relays what one guest sends to another, so a guest
// needs one reachable address (the host's) and nothing else; a relay server later changes nothing here. The host's table is
// the truth: every change goes to every guest as a whole new table (its revision), never as edits.
//
// Members and players are apart: a member is a machine (the host is member 0); each member brings one or more local
// players (a couch), and each player gets a slot, 0 .. max_players - 1, the PlayerId the game uses (online.md section 4).
//
//   auto s = Session::host(UdpTransport::open(port, true), config);           // or Session::join(..., host_address, now)
//   each frame: s->update(now); while (s->poll(e)) ...
//   lobby: s->set_ready(true); host: s->set_settings(blob); s->start(seed);
//   game: s->send(member or kAllMembers, channel, type, data, size)  -> kMessage events with the sender's member
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "endpoint.h"

namespace rac::net {

inline constexpr uint8_t kNoMember = 0xff;
inline constexpr uint8_t kAllMembers = 0xfe;  // send(): every other member
inline constexpr uint8_t kHostMember = 0;
inline constexpr size_t kMaxPlayers = 64;
inline constexpr size_t kMaxNameSize = 32;
inline constexpr size_t kMaxLookSize = 96;  // a player's look (SessionPlayer::look)
inline constexpr size_t kMaxSettingsSize = 512;
inline constexpr const char* kCapabilitySession = "engine.session";
// 1: the lobby of online.md 9.9; 2: also a member's local players change in the lobby (set_local_players)
inline constexpr uint16_t kSessionVersion = 4;  // 2: set_local_players; 3: send_block between guests (through the host);
                                               // 4: set_local_looks

struct SessionPlayer {
    uint8_t slot = 0;         // the game's player index
    uint8_t member = 0;       // whose machine
    uint8_t local_index = 0;  // which of that machine's local players
    bool ready = false;       // (the member's: all its players together)
    std::string name;
    std::string look;  // how this player looks, the game's own words (a skin: docs/skins.md S3); empty: not said
};

struct Roster {
    enum class Phase : uint8_t { kLobby = 0, kRunning = 1 };
    uint32_t revision = 0;
    Phase phase = Phase::kLobby;
    uint8_t max_players = 0;
    std::vector<uint8_t> settings;     // the game's (mode, map, rules), set by the host
    std::vector<SessionPlayer> players;  // by slot
    // the players of one member, by local index
    std::vector<const SessionPlayer*> of_member(uint8_t member) const;
};

struct SessionConfig {
    EndpointConfig endpoint;               // (listen is set by host() / join())
    std::vector<std::string> local_names;  // this machine's players (one at least; none: a dedicated host)
    std::vector<std::string> local_looks;  // their looks (SessionPlayer::look), by local index; may be shorter: the rest empty
    uint8_t max_players = 4;               // (the host's counts)
    // drop-in (online.md 9.20): this machine can join a running game, and a host with it admits a JOIN while the game runs
    // when the joiner and every member have it too (engine.drop_in in the Hello). Off: a running host says "running"
    bool drop_in = false;
    // the state's pages packed at a join (engine.state_pack in the Hello; state_pages_block_packed): on unless a test turns it
    // off to be an older peer
    bool state_pack = true;
};

struct SessionEvent {
    enum class Kind {
        kJoined,         // a guest: the host welcomed us (member() is known)
        kRosterChanged,  // the table changed (roster())
        kStarted,        // the host started the game: seed, settings and the table are final
        kMemberLeft,     // a member left (its players are gone from the next table)
        kMemberJoined,   // the host: a member joined the running game (drop-in; its players are in the table)
        kMessage,        // a game message: member is the sender
        kEnded,          // the session is over for this machine (reason)
    };
    Kind kind = Kind::kMessage;
    uint8_t member = kNoMember;
    Reason reason = Reason::kNone;
    std::string detail;
    Channel channel = Channel::kReliable;
    uint32_t type = 0;
    std::vector<uint8_t> data;
    uint64_t seed = 0;  // kStarted
};

class Session {
public:
    static std::unique_ptr<Session> host(std::unique_ptr<Transport> transport, SessionConfig config);
    static std::unique_ptr<Session> join(std::unique_ptr<Transport> transport, SessionConfig config, const Address& host,
                                         uint64_t now_us);
    ~Session();

    bool valid() const { return endpoint_->valid() && error_.empty(); }
    const std::string& error() const { return error_.empty() ? endpoint_->error() : error_; }
    bool is_host() const { return host_; }
    uint8_t member() const { return member_; }  // kNoMember until a guest is welcomed
    const Roster& roster() const { return roster_; }
    bool ended() const { return ended_; }
    uint64_t seed() const { return seed_; }  // the running game's, the same on every machine; 0 before the start
    // a guest that joined a game already running (drop-in): its Lockstep starts at the tick the host gives it
    bool joined_running() const { return joined_running_; }

    void set_ready(bool ready);
    // this machine's local players, in the lobby (a player pressing Start on another pad, or one leaving the couch): the
    // whole new list. Players keep their slot by local index, so removing one renumbers those after it. The machine's
    // readiness goes back to not ready (the newcomer has a say). A guest needs one at least, and a host that agreed
    // engine.session version 2 (can_change_local_players); the host refuses a list that does not fit max_players, and the
    // guest then sees no change. false: not now, or it cannot fit in the table as this machine sees it.
    bool set_local_players(std::vector<std::string> names);
    bool can_change_local_players() const;
    // this machine's players' looks, by local index, at any time (a running game too): cosmetic, so nobody's readiness
    // changes. They travel with the table, after what an older peer reads of it. false: ended, not welcomed yet, or a host
    // without engine.session 4
    bool set_local_looks(std::vector<std::string> looks);
    // host only, in the lobby
    bool set_settings(const std::vector<uint8_t>& settings);
    bool start(uint64_t seed);  // false unless every member is ready (the host's own readiness included)
    // keep_out: the player's own choice (the lobby's Remove): who comes from the same address (an IPv6 /64) is refused with
    // kKicked for ten minutes; those already in stay. Without it (a game that drops a machine) that one may come back
    // `why`: what that machine is told (protocol.h: a close reason)
    bool kick(uint8_t member, bool keep_out = false, Reason why = Reason::kKicked);
    // the host: the game is on a public list. A second machine from one address is then refused (kSessionFull) where that
    // address would have more than half of the places
    void set_listed(bool listed) { listed_ = listed; }

    // a game message (type >= kFirstGameMessageType; a service's, 16 .. 31, as lockstep.h's) to one member or kAllMembers; a guest's to another guest goes through
    // the host (kSequenced is then delivered as kUnreliable: a relayed message has the relay's type)
    bool send(uint8_t to, Channel channel, uint32_t type, const void* data, size_t size);
    // a game message larger than kMaxMessageSize (a state transfer), up to kMaxBlockSize, on the reliable channel in order with
    // the other reliable messages; it arrives as one kMessage. The host to one member, a guest to the host, and (engine.
    // session 3, can_relay_block) a guest to another guest, passed on by the host. false: refused, or the peer cannot.
    bool send_block(uint8_t to, uint32_t type, const void* data, size_t size);
    // a guest: its blocks may go to another guest (passed on by the host, engine.session 3 agreed with the host; the host
    // passes it only to a guest that agreed 3 too, otherwise it is dropped there). A room's host that is a guest sends its
    // room's state this way (online.md 9.21, F4)
    bool can_relay_block() const;
    // the host: that member agreed engine.state_pack (its state may go packed); a guest: the host agreed it (`member` unused)
    bool state_pack_with(uint8_t member) const;
    void leave(uint64_t now_us);

    void update(uint64_t now_us);
    bool poll(SessionEvent& out);
    Endpoint& endpoint() { return *endpoint_; }
    // a member's connection as this machine sees it: the host sees every guest's, a guest only the host's (others: 0 / none)
    uint64_t rtt_us(uint8_t member) const;
    Address address_of(uint8_t member) const;

private:
    struct Member {
        uint8_t id = kNoMember;
        PeerId peer = kNoPeer;
        bool joined = false;
        uint64_t since = 0;  // connected
        Address source;      // Session::source_of: empty until known
        bool ready = false;
        std::vector<std::string> names, looks;
    };
    Session(std::unique_ptr<Transport> transport, SessionConfig config, bool host);
    void on_message(const Event& e);
    void host_message(Member& m, const Event& e);
    void guest_message(const Event& e);
    void rebuild_roster();
    void broadcast_roster();
    void send_engine(PeerId peer, uint32_t type, const std::vector<uint8_t>& body);
    Member* member_by_peer(PeerId peer);
    Address source_of(PeerId peer) const;
    Reason refused(const Member& m, size_t players) const;  // by where it comes from: kKicked, kSessionFull, or kNone
    void trim_waiting(uint64_t now);
    struct KeptOut {
        Address source;
        uint64_t until;
    };
    std::vector<KeptOut> kept_out_;
    bool listed_ = false;
    uint64_t now_ = 0;  // the last update's
    void end(Reason reason, const std::string& detail = {});

    std::unique_ptr<Endpoint> endpoint_;
    SessionConfig config_;
    bool host_;
    std::string error_;
    uint8_t member_ = kNoMember;
    bool ready_ = false;
    bool ended_ = false;
    bool joined_running_ = false;
    uint64_t seed_ = 0;  // the host's, from start(); a guest's, from its kStart
    PeerId host_peer_ = kNoPeer;
    bool drop_in_ok(PeerId joiner) const;
    std::vector<Member> members_;  // the host's: the guests
    Roster roster_;
    std::deque<SessionEvent> events_;
};

}  // namespace rac::net
