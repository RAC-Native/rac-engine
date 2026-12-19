#pragma once
// rac/net/game_lobby.h - GameLobby: a game's own multiplayer lobby over LobbyModel, with what every game of the series does
// the same way: opening the running game to friends or a lobby before it, the online list and its relay, joining by address,
// code or list, the start together (each machine to the host's level, the host's game held until all are there), and joining
// again after a refusal for the level. From rac1 (its docs/multiplayer-menus.md 10, 11), where it was written first.
//
// The game gives GameLobbyHooks: what it is (its Hello), where it is (title, level), and its play over the network. No page,
// no text for the player: the game's menus show the fields below. docs/net-game.md: the whole list for a new game.
//
// One thread (the host's main one) but for look(), join_listed() and server(), which a menu may call from the game's.
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <rac/net/directory.h>
#include <rac/net/lobby.h>

namespace rac::net {

// What the host's game is, in the lobby's setting bytes (Session's game settings). A byte a host does not send reads as 0.
struct GameSettings {
    static constexpr uint8_t kHostPad = 0, kCopilot = 1, kHeroes = 2, kFree = 3;
    uint8_t driver = kHostPad;      // byte 0: who steers: the host's pad, every pad together, a hero each, each his own game
    bool drop_in = false;           // byte 1: a machine may join the running game
    bool enhancements_off = false;  // byte 2: the host plays with every enhancement off
    bool independent = false;       // byte 3: (free) nothing shared
    bool synced = false;            // byte 4: (heroes) one inventory, the death countdown
    // the lobby before the game: bytes 5..7, sent only with `room`
    bool room = false;
    int32_t level = -1;     // the level the host's game starts on
    bool starting = false;  // the host chose Start
    int32_t go = -1;        // the level the host is on now: the guests go there; -1 not yet

    std::vector<uint8_t> bytes() const;
    static GameSettings of(const std::vector<uint8_t>& bytes);
};

struct GameLobbyHooks {
    // the lobby's configuration: the game's Hello (game id, build, capabilities), the local players' looks, punching
    std::function<LobbyConfig(const std::string& relay, bool drop_in)> config;
    // the settings of a game opened here, before the room's bytes (the game's switches: enhancements_off)
    std::function<void(GameSettings&)> settings;
    // where this machine is: on the title or loading from it; the level of its game; a level's name for the online list
    // (empty: none)
    std::function<bool()> on_title;
    std::function<int32_t()> level;
    std::function<std::string(int32_t level)> level_name;
    // the online list's server instead of the player's choice (an empty string: no list); none: the player's, or the default
    std::function<std::optional<std::string>()> server_override;
    std::function<void(const std::string& line)> log;
    std::function<uint64_t()> now_us;  // (tests; empty: the steady clock)

    // the play over the network (the game's, over Lockstep / Progress / Presence)
    std::function<void(Session& session, const GameSettings& settings)> play_start;
    std::function<void()> play_stop;
    std::function<bool()> play_active;
    std::function<void()> play_pump;             // each host frame while the session runs
    std::function<void(uint64_t us)> hold_host;  // the play started: how long the host waits for the guests' requests (0: not)
    // before the play: the game's frames held (the picture stays); in play with no load, scene or dialog; for how many frames
    std::function<void(bool on)> hold;
    std::function<bool()> quiet;
    std::function<uint32_t()> quiet_frames;
    // this machine's way to the host's level: start it, and is it there and quiet
    std::function<void(int32_t level)> go;
    std::function<bool()> there;
    // after a refusal by a running game for its level: on its way there; there, true once
    std::function<bool()> travelling;
    std::function<bool()> travel_done;
    std::function<int32_t()> host_level;  // free: the level the host plays on, -1 not known
};

// The online list as a page shows it
struct DirectoryView {
    bool off = false;  // (no server)
    Directory::State state = Directory::State::kConnecting;
    std::string name, message, problem;
    std::vector<DirectoryGame> games;
    bool published = false;       // this machine's game is on the list
    std::string publish_problem;  // why it is not, when the server refused it
};

class GameLobby {
public:
    explicit GameLobby(GameLobbyHooks hooks);  // (lobby is made at the first reset, below)
    GameLobby(const GameLobby&) = delete;
    GameLobby& operator=(const GameLobby&) = delete;

    void reset();  // the lobby made again, idle, with relay and drop_in as set

    // "Open this game": hosting with up to 4, drop-in, started alone at once (friends join the running game)
    void open_this_game();
    // a lobby before the game: the players come in first. start_room: its Start, the host's game loading from now on (false:
    // a guest is not ready); the play starts in frame() once everybody is there
    void open_room(int32_t level);
    bool start_room();
    bool settings(GameSettings& out) const;  // what the host's game is (false: no word yet)
    // the address in `address`, the code in `code`, the list's game `id` (false: gone, full, or another build's)
    void join_address(const std::optional<HostKey>& key = std::nullopt);
    void join_code();
    bool join_listed(const std::string& id);

    DirectoryView look();   // the list as it is now, and looked at: asked again every few seconds meanwhile
    void server_changed();  // `server` edited: the next look asks the new one
    std::string server_address() const;

    void frame();  // once per host frame, on the main thread

    // what the pages edit and show
    std::unique_ptr<LobbyModel> lobby;
    char name[kMaxNameSize + 1] = {};
    char guest2[kMaxNameSize + 1] = "Player 2";
    char game_name[64] = {};  // (the local network's list's; empty: the player's name)
    char relay[128] = {};
    char code[192] = {};    // (a game of the online list: its code with its relay, "K7QM-2XA@host:port")
    char server[256] = {};  // the online list's server, as typed; empty: the project's (kDefaultDirectory)
    bool listed = false;    // this machine's open game is on the online list, for anyone to join; else friends with its code
    char address[128] = {};
    std::optional<HostKey> address_key;  // the host's at that address, when the online list gave it: nobody else is accepted
    int max_players = 4;
    bool lan = true, use_relay = true, pause = true, ready = false;
    bool drop_in = true;    // the sessions offer drop-in (a joiner may join a running game)
    bool open_now = false;  // "Open this game": the host starts alone at once, friends drop in
    bool open_free = false;         // each their own game, progress shared (free), instead of together (heroes)
    bool open_independent = false;  // with open_free: nothing shared
    int rejoin = 0;  // how this machine last joined (1 the address, 2 the code): joined again the same way once on the host's level
    // (the server's relay not known yet: a game to open or a code to join waits for its answer, a few seconds at most)
    enum class Wait { kNo, kOpen, kCode } wait = Wait::kNo;
    uint64_t wait_until = 0;
    // the lobby before the game: hosted or joined from there and not playing yet; its Start chosen (the host), or seen (a
    // guest); the level the host's game starts on; when a host in play stops waiting for who is not there
    bool room = false, starting = false;
    int32_t room_level = 0;
    uint64_t room_until = 0;
    int32_t room_to = -1;        // (a guest: the level it is going to)
    std::string waiting;         // who the start waits for, said over the picture (empty: nobody)
    uint32_t waiting_drawn = 0;  // (frames since those words last changed: the picture held has them in)
    uint32_t tag = 0;  // this machine's open game, the same on the local network and on the online list (one row for both)
    int driver = 0;    // (for a game's test pages)
    std::string last_event;

private:
    void remake(const std::string& with_relay, bool with_drop_in);
    void open_wait();
    void open_game();
    void join_code_now();
    bool relay_to_wait_for();
    std::string relay_of() const;
    Directory* directory_locked();
    void publish_locked();
    void directory_frame();
    void room_over();
    void room_wait(const std::string& who);
    void room_say(int32_t go);
    void room_frame();
    Address resolve(std::string* err) const;
    uint64_t now_us() const;
    void say(const std::string& line) const { hooks_.log(line); }

    GameLobbyHooks hooks_;
    mutable std::mutex directory_mutex_;
    std::unique_ptr<Directory> directory_;
    bool directory_changed_ = false, was_published_ = false;
    uint64_t look_until_ = 0;
    std::string was_problem_, said_code_;
};

// a game of the local network's list: its name, and its tag (0 none)
std::string lan_game_name(const LanServer& g, uint32_t* tag = nullptr);
// this computer's name, at most 15 ASCII letters (two machines' players then differ), or `fallback`
std::string computer_name(const std::string& fallback);

}  // namespace rac::net
