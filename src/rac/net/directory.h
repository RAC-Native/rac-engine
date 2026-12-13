#pragma once
// rac/net/directory.h - the client of a network directory (docs/online.md 9.26): the public list of open games that a RAC
// Native Network server keeps (github.com/RAC-Native/rac-native-network, docs/protocol.md there). A game browses the list,
// and a host puts its game on it. The player chooses the server; joining goes through the relay that server names, with an
// ordinary session code, so nothing in the session knows how its players found each other.
//
//   Directory net({.hello = hello, .server = settings.server});   // kDefaultDirectory until the player changes it
//   each frame:  net.update(now);
//   the list:    net.browse(true); if (net.revision() != drawn) redraw(net.games());
//                lobby.join_code(net.join_code(game), names, now)       (or join_address(game.address, names, now, game.key))
//   a host:      lobby.set_relay(net.relay()); lobby.host(...); then each frame, while the game is open to everyone:
//                net.publish({.name = "Veldin together", .mode = "coop", .code = lobby.full_code(), ...});   net.unpublish()
//
// Every listed game has its host's key, so a relay, or anyone else on the way, cannot stand in for the host (online.md 9.27).
// A game sees only its own games: the directory keeps a list per game id, and what it sends for another is dropped here too.
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "address.h"
#include "host_key.h"
#include "https.h"
#include "protocol.h"

namespace rac::net {

// The project's own server, a game's default until the player chooses another.
inline constexpr char kDefaultDirectory[] = "rac.daino.dev";

// What a player types: "rac.example.org", "rac.example.org:8443", or a self-signed server's "https://host:port#sha256=<pin>".
struct DirectoryAddress {
    std::string url;  // "https://host[:port]"
    std::string pin;  // the certificate's key (https.h), empty: checked as usual
};
bool parse_directory_address(std::string_view text, DirectoryAddress& out);

struct DirectoryConfig {
    Hello hello;                       // the game's: its id, its build, and its "sim:" capability
    std::string server = kDefaultDirectory;  // the player's choice, as typed
    std::unique_ptr<HttpClient> http;  // none: open_https()
    uint64_t refresh_us = 5'000'000;   // browsing: the list is asked for this often
};

// A game to list. Texts that are too long are cut; control characters are dropped.
struct DirectoryEntry {
    std::string name;              // what players see; not empty
    std::string mode, map;         // the game's own words for them
    std::string code;              // the host's code with its relay (LobbyModel::full_code()), which must be the directory's ...
    uint16_t port = 0;             // ... or an open UDP port on this machine. It publishes this machine's address: ask first
    std::optional<HostKey> key;    // with port: LobbyModel::host_key() (a full code has it)
    int players = 1, max_players = 4;
    bool playing = false;          // the game has started
    bool password = false;         // shown to players; asking for it is the game's work (EndpointConfig::accept), not the session's
    bool drop_in = false;          // it can be joined while it plays
    std::vector<std::pair<std::string, std::string>> extra;  // the game's own (difficulty, rules), 16 at most
    bool operator==(const DirectoryEntry&) const = default;
};

// A game on the list.
struct DirectoryGame {
    std::string id, name, mode, map, build;
    std::string code;      // joined through the relay (Directory::join_code) ...
    Address address;       // ... or directly
    HostKey key{};         // the host's
    int players = 0, max_players = 0;
    bool playing = false, password = false, drop_in = false;
    bool compatible = false;  // the same protocol and the same simulation: the only ones this build can join
    uint32_t age_s = 0;
    std::vector<std::pair<std::string, std::string>> extra;
    bool full() const { return players >= max_players; }
    bool joinable() const { return compatible && !full() && (!playing || drop_in); }
};

class Directory {
public:
    explicit Directory(DirectoryConfig config);
    ~Directory();  // takes this machine's game off the list (one listed a moment ago may stay until the server forgets it)
    Directory(const Directory&) = delete;
    Directory& operator=(const Directory&) = delete;

    void update(uint64_t now_us);

    enum class State { kConnecting, kReady, kUnusable };  // kUnusable: for good, problem() says why
    State state() const { return state_; }
    const std::string& problem() const { return problem_; }  // the latest failure, empty once it is over
    const std::string& name() const { return name_; }        // the network's
    const std::string& message() const { return message_; }  // a line from who runs it
    const std::string& relay() const { return relay_; }      // "host:port", for LobbyModel::set_relay; empty: none
    uint64_t revision() const { return revision_; }          // changes when anything here or in games() does

    void browse(bool on);
    void refresh() { next_list_ = 0; }
    const std::vector<DirectoryGame>& games() const { return games_; }  // newest first
    std::string join_code(const DirectoryGame& game) const;             // for LobbyModel::join_code, with the relay and the key in it

    void publish(DirectoryEntry entry);  // list this game, or change it; call it as often as wanted
    void unpublish();
    bool published() const { return !lobby_id_.empty(); }
    const std::string& publish_problem() const { return publish_problem_; }

private:
    enum class Ask : uint8_t { kNothing, kInfo, kList, kCreate, kUpdate, kForget };
    struct Failure {
        std::string code, message;
    };
    uint64_t send(const char* method, const std::string& path, std::string body = {}, const std::string& token = {});
    std::string games_path() const;
    std::string entry_json(bool create) const;
    void on_info(const HttpResponse& r, uint64_t now);
    void on_list(const HttpResponse& r, uint64_t now);
    void on_listing(Ask ask, const HttpResponse& r, uint64_t now);
    void update_listing(uint64_t now);
    void fail(std::string& where, std::string what);

    DirectoryConfig config_;
    DirectoryAddress server_;
    std::string sim_;
    State state_ = State::kConnecting;
    std::string problem_, name_, message_, relay_;
    uint64_t revision_ = 1, heartbeat_us_ = 15'000'000;

    uint64_t info_id_ = 0, next_info_ = 0;
    int info_failures_ = 0;

    bool browsing_ = false;
    uint64_t list_id_ = 0, next_list_ = 0;
    std::vector<DirectoryGame> games_;

    bool wanted_ = false;       // the game should be on the list
    bool refused_ = false;      // the directory does not accept it as it is: wait for a change
    DirectoryEntry entry_, sent_;
    std::string lobby_id_, token_, publish_problem_;
    uint64_t listing_id_ = 0, next_listing_ = 0;
    Ask listing_ask_ = Ask::kNothing;
    int listing_failures_ = 0;
};

}  // namespace rac::net
