// rac/net/game_lobby.cpp - see game_lobby.h.
#include "game_lobby.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <rac/net/transport.h>

#if defined(_WIN32)
#else
#include <unistd.h>
#endif

namespace rac::net {

namespace {
constexpr uint64_t kServerWaitUs = 5'000'000;  // the server's relay waited for before a code is made or joined without it
constexpr uint64_t kRoomWaitUs = 60'000'000;   // the host in play waits this long for who is missing
constexpr uint64_t kHoldHostUs = 10'000'000;   // the play started together: the host holds for the guests' requests
constexpr uint32_t kPictureFrames = 90;        // the game held only once its picture is there (a level fades in)
constexpr uint32_t kWordsFrames = 8;           // ... with the words that say who is missing
constexpr int kPlayers = 4;
}  // namespace

std::vector<uint8_t> GameSettings::bytes() const {
    std::vector<uint8_t> b = {driver, static_cast<uint8_t>(drop_in), static_cast<uint8_t>(enhancements_off),
                              static_cast<uint8_t>(independent && driver == kFree), static_cast<uint8_t>(synced && driver == kHeroes)};
    if (room) {
        b.push_back(static_cast<uint8_t>(level + 1));
        b.push_back(static_cast<uint8_t>(starting));
        b.push_back(static_cast<uint8_t>(go + 1));
    }
    return b;
}
GameSettings GameSettings::of(const std::vector<uint8_t>& b) {
    GameSettings s;
    const auto at = [&](size_t i) { return i < b.size() ? b[i] : uint8_t{0}; };
    s.driver = at(0);
    s.drop_in = at(1) == 1;
    s.enhancements_off = at(2) == 1;
    s.independent = s.driver == kFree && at(3) == 1;
    s.synced = s.driver == kHeroes && at(4) == 1;
    if (b.size() >= 8) {
        s.room = true;
        s.level = static_cast<int32_t>(b[5]) - 1;
        s.starting = b[6] != 0;
        s.go = static_cast<int32_t>(b[7]) - 1;
    }
    return s;
}

std::string lan_game_name(const LanServer& g, uint32_t* tag) {
    const std::string s(g.info.begin(), g.info.end());
    const size_t at = s.find('\0');
    if (tag != nullptr) *tag = at != std::string::npos ? static_cast<uint32_t>(std::strtoul(s.c_str() + at + 1, nullptr, 10)) : 0;
    return s.empty() ? g.address.to_string() : s.substr(0, at);
}

std::string computer_name(const std::string& fallback) {
    char h[256] = {};
#if defined(_WIN32)
    const char* c = std::getenv("COMPUTERNAME");
    if (c != nullptr) std::snprintf(h, sizeof h, "%s", c);
#else
    if (gethostname(h, sizeof h - 1) != 0) h[0] = 0;
#endif
    std::string n;
    for (const char* q = h; *q != 0 && n.size() < 15; ++q)
        if (*q > 0x20 && *q < 0x7f && *q != '.') n += *q;
        else if (*q == '.') break;
    return n.empty() ? fallback : n;
}

GameLobby::GameLobby(GameLobbyHooks hooks) : hooks_(std::move(hooks)) {}

uint64_t GameLobby::now_us() const {
    if (hooks_.now_us) return hooks_.now_us();
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}
Address GameLobby::resolve(std::string* err) const {
    const LobbyConfig c = hooks_.config(relay, drop_in);
    return c.resolve ? c.resolve(address, kDefaultHostPort, err) : UdpTransport::resolve(address, kDefaultHostPort, err);
}

void GameLobby::remake(const std::string& with_relay, bool with_drop_in) {
    lobby = std::make_unique<LobbyModel>(hooks_.config(with_relay, with_drop_in));
}
void GameLobby::reset() { remake(relay, drop_in); }

// ---- the online list ----
// (the mutex held) the client, made at the first use; null: no server
Directory* GameLobby::directory_locked() {
    const std::string at = server_address();
    if (at.empty()) return nullptr;
    if (directory_changed_) directory_.reset(), directory_changed_ = false;
    if (!directory_) {
        DirectoryConfig c;
        c.hello = hooks_.config("", true).hello;
        c.server = at;
        directory_ = std::make_unique<Directory>(std::move(c));
        say("online list: " + at);
    }
    return directory_.get();
}
std::string GameLobby::server_address() const {
    if (const std::optional<std::string> v = hooks_.server_override()) return *v;
    return server[0] != 0 ? server : kDefaultDirectory;
}
void GameLobby::server_changed() {
    std::lock_guard<std::mutex> lock(directory_mutex_);
    directory_changed_ = true;
}
// the relay for this machine's codes: the player's own, else the online list's server's
std::string GameLobby::relay_of() const {
    if (relay[0] != 0) return relay;
    std::lock_guard<std::mutex> lock(directory_mutex_);
    return directory_ ? directory_->relay() : std::string();
}
// a relay to ask the server for first? (starts asking)
bool GameLobby::relay_to_wait_for() {
    if (relay[0] != 0) return false;
    std::lock_guard<std::mutex> lock(directory_mutex_);
    const Directory* d = directory_locked();
    return d != nullptr && d->state() == Directory::State::kConnecting && d->problem().empty();
}
// this machine's open game on the list, or off it
void GameLobby::publish_locked() {
#if defined(__WIIU__)
    {  // (never on the Wii U: docs/online.md 9.32, lobby.cpp's LobbyModel::host)
        if (directory_) directory_->unpublish();
        return;
    }
#endif
    LobbyModel& l = *lobby;
    const LobbyState st = l.state();
    const bool on = listed && relay[0] == 0 && l.is_host() && !l.full_code().empty() &&
                    (st == LobbyState::kHosting || (st == LobbyState::kRunning && l.session() != nullptr && !l.session()->ended()));
    if (l.session() != nullptr) l.session()->set_listed(on);
    if (!on) {
        if (directory_) directory_->unpublish();
        return;
    }
    Directory* d = directory_locked();
    if (d == nullptr) return;
    DirectoryEntry e;
    e.name = name;
    e.mode = !open_free ? "coop" : open_independent ? "independent" : "free";
    e.map = hooks_.level_name(room ? room_level : hooks_.level());  // (in the lobby: the one the save chosen starts on)
    e.code = l.full_code();
    e.players = static_cast<int>(l.rows().size());
    e.max_players = kPlayers;
    e.playing = st == LobbyState::kRunning;
    e.drop_in = true;
    if (tag != 0) e.extra.push_back({"tag", std::to_string(tag)});
    d->publish(std::move(e));
}
void GameLobby::directory_frame() {
    const uint64_t now = now_us();
    std::lock_guard<std::mutex> lock(directory_mutex_);
    publish_locked();
    if (!directory_) return;
    directory_->browse(now < look_until_);
    directory_->update(now);
    if (directory_->published() != was_published_) {
        was_published_ = directory_->published();
        say(std::string("online list: this game is ") + (was_published_ ? "on it" : "off it"));
    }
    const std::string& problem = directory_->publish_problem().empty() ? directory_->problem() : directory_->publish_problem();
    if (problem != was_problem_) {
        was_problem_ = problem;
        say("online list: " + (problem.empty() ? std::string("answering again") : problem));
    }
}
DirectoryView GameLobby::look() {
    DirectoryView v;
    std::lock_guard<std::mutex> lock(directory_mutex_);
    const Directory* d = directory_locked();
    v.off = d == nullptr;
    if (d == nullptr) return v;
    look_until_ = now_us() + 2'000'000;
    v.state = d->state();
    v.name = d->name();
    v.message = d->message();
    v.problem = d->problem();
    v.games = d->games();
    v.published = d->published();
    v.publish_problem = d->publish_problem();
    return v;
}
bool GameLobby::join_listed(const std::string& id) {
    std::string with_code, at;
    HostKey key{};
    {
        std::lock_guard<std::mutex> lock(directory_mutex_);
        if (!directory_) return false;
        for (const DirectoryGame& g : directory_->games()) {
            if (g.id != id || !g.joinable()) continue;
            if (!g.code.empty()) with_code = directory_->join_code(g);
            else at = g.address.to_string(), key = g.key;
        }
    }
    if (with_code.empty() && at.empty()) return false;
    if (with_code.size() >= sizeof code || at.size() >= sizeof address) return false;
    if (!with_code.empty()) {
        std::snprintf(code, sizeof code, "%s", with_code.c_str());
        join_code();
    } else {
        std::snprintf(address, sizeof address, "%s", at.c_str());
        join_address(key);
    }
    return true;
}

// ---- hosting and joining ----
void GameLobby::open_this_game() {
    room = starting = false;
    open_wait();
}
void GameLobby::open_room(int32_t level) {
    room = true;
    starting = false;
    room_level = level;
    open_wait();
}
void GameLobby::open_wait() {
    if (use_relay && relay_to_wait_for()) {  // (the code needs the server's relay: opened once it answers, frame)
        wait = Wait::kOpen;
        wait_until = now_us() + kServerWaitUs;
        return;
    }
    open_game();
}
void GameLobby::open_game() {
    const std::string by = relay_of();
    wait = Wait::kNo;
    remake(by, true);
    HostOptions o;
    o.local_names = {name};
    // (the local network's list: the name, then the game's tag after a 0)
    tag = static_cast<uint32_t>(now_us() * 2654435761u) | 1u;
    o.name = (game_name[0] != 0 ? game_name : name) + std::string(1, '\0') + std::to_string(tag);
    o.max_players = kPlayers;
    o.lan = lan;
    o.relay = use_relay && !by.empty();
    o.host_can_pause = pause;
    GameSettings s;
    s.driver = open_free ? GameSettings::kFree : GameSettings::kHeroes;
    s.drop_in = true;
    s.independent = open_free && open_independent;
    s.synced = !open_free;
    hooks_.settings(s);
    s.room = room;
    s.level = room_level;
    s.starting = starting;
    o.game_settings = s.bytes();
    hooks_.play_stop();
    lobby->host(o, now_us());
    ready = false;
    rejoin = 0;
    open_now = !room;
}
void GameLobby::join_address(const std::optional<HostKey>& key) {
    address_key = key;
    wait = Wait::kNo;
    std::string err;
    const Address at = resolve(&err);
    if (at.family == Address::Family::kNone) {
        last_event = err.empty() ? "cannot resolve" : err;
    } else {
        hooks_.play_stop();
        remake(relay, drop_in);
        lobby->join_address(at, {name}, now_us(), address_key);
        rejoin = 1;
    }
    ready = false;
}
void GameLobby::join_code() {
    if (std::strchr(code, '@') == nullptr && relay_to_wait_for()) {  // (a code without its relay: the server's)
        wait = Wait::kCode;
        wait_until = now_us() + kServerWaitUs;
        return;
    }
    join_code_now();
}
void GameLobby::join_code_now() {
    const std::string by = relay_of();
    wait = Wait::kNo;
    hooks_.play_stop();
    remake(by, drop_in);
    lobby->join_code(code, {name}, now_us());
    ready = false;
    rejoin = 2;
}

// ---- the lobby before the game ----
// The host's Start: its game loads; once on its level the guests are told it and go there, not ready meanwhile; each says
// ready again once there, and waits. The host's game waits at its first quiet frame for them, saying who is missing, a
// minute at most (who is missing then is let go: it joins again by itself, as one who comes later), and the session starts:
// the state goes over as at any start. Where each plays his own game (free, independent) nobody waits
bool GameLobby::settings(GameSettings& out) const {
    const std::vector<uint8_t> b = lobby->game_settings();
    if (b.empty()) return false;
    out = GameSettings::of(b);
    return true;
}
void GameLobby::room_over() {
    room = starting = false;
    room_until = 0;
    room_to = -1;
    waiting.clear();
    hooks_.hold(false);
}
// the game held while somebody is missing, once its picture is there with the words that say who
void GameLobby::room_wait(const std::string& who) {
    if (who != waiting) {
        waiting = who;
        waiting_drawn = 0;
        say("the lobby: waiting for " + who);
    }
    ++waiting_drawn;
    hooks_.hold(hooks_.quiet_frames() >= kPictureFrames && waiting_drawn > kWordsFrames);
}
void GameLobby::room_say(int32_t go) {
    GameSettings s = GameSettings::of(lobby->game_settings());
    s.room = true;
    s.level = room_level;
    s.starting = starting;
    s.go = go;
    lobby->set_game_settings(s.bytes());
}
bool GameLobby::start_room() {
    if (!room || starting || !lobby->is_host() || !lobby->not_ready().empty()) return false;
    starting = true;
    room_until = 0;
    room_say(-1);
    return true;
}
void GameLobby::room_frame() {
    if (!room) return;
    const LobbyState st = lobby->state();
    if (st == LobbyState::kEnded) {
        hooks_.hold(false);
        waiting.clear();
        return;  // (the lobby's page says why; a guest left behind joins again once there: frame)
    }
    GameSettings s;
    if (st == LobbyState::kRunning) {
        // (a game already going on where each is on his own level, joined from the title: to the host's level first)
        if (!lobby->is_host() && hooks_.on_title() && !hooks_.travelling() && settings(s) && s.driver == GameSettings::kFree) {
            const int32_t level = hooks_.host_level();
            if (level < 0) return;  // (its word on its way, or it is between two levels)
            hooks_.go(level);
        }
        return room_over();
    }
    if (lobby->is_host() && !lobby->code().empty() && said_code_ != lobby->code()) {
        said_code_ = lobby->code();
        say("the lobby: its code is " + said_code_);
    }
    if (st == LobbyState::kIdle || !starting) {
        if (st != LobbyState::kLobby || lobby->is_host()) return;
        if (!settings(s) || !s.starting) return;
        starting = true;
        if (s.driver == GameSettings::kHeroes) lobby->set_ready(false);  // (ready again once there; free: nobody waits)
        say("the lobby: the host has started");
    }
    if (!lobby->is_host()) {
        if (!settings(s)) return;
        // (at once to the level the host's game starts on, while the host's loads too; elsewhere if it turns out another)
        const int32_t to = s.go >= 0 ? s.go : s.level;
        if (to >= 0 && to != room_to) {
            room_to = to;
            if (room_until == 2) lobby->set_ready(false);
            room_until = 1;
            hooks_.hold(false);
            hooks_.go(to);
        }
        if (s.driver != GameSettings::kHeroes || room_to < 0) return;  // (free: the session starts with the host's game)
        if (!hooks_.there()) return;
        if (room_until != 2 && s.go == room_to) {
            room_until = 2;
            say("the lobby: on the host's level, waiting for the start");
            lobby->set_ready(true);
        }
        std::string host;
        for (const LobbyRow& r : lobby->rows())
            if (r.host) host = r.name;
        return room_wait(host);
    }
    if (hooks_.on_title()) return;  // (the host's game loading)
    const bool each_own = open_free;
    const uint64_t now = now_us();
    const int32_t level = hooks_.level();
    if (!each_own && settings(s) && s.go != level) room_say(level);
    if (!each_own) {
        if (!hooks_.quiet()) {
            waiting.clear();
            return hooks_.hold(false);
        }
        const std::vector<LobbyRow> missing = lobby->not_ready();
        if (!missing.empty()) {
            if (room_until == 0) {
                room_until = now + kRoomWaitUs;
                say("the lobby: the host is there, waiting for " + std::to_string(missing.size()));
            }
            std::string who;
            for (const LobbyRow& r : missing) who += (who.empty() ? "" : ", ") + r.name.substr(0, 12);
            room_wait(who);
            if (now < room_until) return;
            for (const LobbyRow& r : missing) {
                say("the lobby: " + r.name + " is not there after " + std::to_string(kRoomWaitUs / 1'000'000) + " s: starting without");
                lobby->session()->kick(r.member);  // (slow, not unwanted: it may come back)
            }
            return;  // (the session starts at the next frame)
        }
    }
    if (!lobby->start_now(now)) return;
    say("the lobby: the game starts with " + std::to_string(lobby->rows().size()) + " players");
    hooks_.hold_host(each_own ? 0 : kHoldHostUs);
    room_over();
}

void GameLobby::frame() {
    if (wait != Wait::kNo && (!relay_to_wait_for() || now_us() >= wait_until)) {  // (answered, or not in time)
        if (wait == Wait::kOpen) open_game();
        else join_code_now();
    }
    lobby->update(now_us());
    for (std::string line; lobby->poll_log(line);) say("the way to " + line);
    directory_frame();
    // (refused by a running game for its level, this machine went there: the same join again. The refusal ends the session
    // inside the game's play, which drives it, so the lobby may still say running with its session ended)
    const LobbyState ls = lobby->state();
    const bool over = ls == LobbyState::kEnded || ls == LobbyState::kIdle ||
                      (ls == LobbyState::kRunning && (lobby->session() == nullptr || lobby->session()->ended()));
    if (rejoin != 0 && over && hooks_.travel_done()) {
        hooks_.play_stop();
        remake(relay_of(), drop_in);
        ready = false;
        last_event = "joining again, on the host's level";
        if (room) starting = false, room_until = 0, room_to = -1;  // (the lobby before the game, left behind: in again)
        if (rejoin == 2) {
            lobby->join_code(code, {name}, now_us());
        } else {
            std::string err;
            const Address at = resolve(&err);
            if (at.family == Address::Family::kNone) last_event = err.empty() ? "cannot resolve" : err;
            else lobby->join_address(at, {name}, now_us(), address_key);
        }
    }
    // "Open this game": once hosting, ready and started alone; friends then join the running game (drop-in)
    if (open_now && lobby->state() == LobbyState::kHosting && lobby->is_host()) {
        open_now = false;
        lobby->set_ready(true);
        if (!lobby->start(now_us())) last_event = "could not start alone";
    }
    room_frame();
    SessionEvent e;
    while (lobby->poll(e)) {
        switch (e.kind) {
            case SessionEvent::Kind::kMemberLeft: last_event = "member " + std::to_string(e.member) + " left"; break;
            case SessionEvent::Kind::kStarted: last_event = "started, seed " + std::to_string(e.seed); break;
            default: break;
        }
    }
    // once running the game drives the session (its Lockstep pumps it)
    if (lobby->state() == LobbyState::kRunning && lobby->session()) {
        if (!hooks_.play_active()) hooks_.play_start(*lobby->session(), GameSettings::of(lobby->game_settings()));
        hooks_.play_pump();
    } else if (hooks_.play_active()) {
        hooks_.play_stop();
    }
}

}  // namespace rac::net
