// rac/net/game_lobby.h on the simulated network, with a toy game behind the hooks: the settings' bytes; a game opened from
// a lobby, its guest going to the host's level and the two starting together with the same settings; nobody waited for where
// each plays his own game; a guest who never arrives let go after a minute; a guest refused by a running game joining again
// by itself; "open this game" started alone.
#include <rac/net/game_lobby.h>

#include <map>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;

struct World {
    LoopbackNetwork net{37};
    uint64_t now = 1'000'000;
    std::map<std::string, Address> names;
};

// a machine: the lobby and a game that takes `load` frames to reach a level (load < 0: it never does)
struct Machine {
    World& w;
    uint64_t seed;
    bool title = true, held = false, playing = false, travel_done = false, travelling = false;
    int32_t at = -1, to = -1, load = 30, left = 0, host_level = -1;
    uint32_t quiet = 0, starts = 0, stops = 0;
    uint64_t hold_host = 0;
    GameSettings with;
    Session* session = nullptr;
    std::vector<std::string> log;
    GameLobby lobby;

    Machine(World& world, uint64_t s, const char* name) : w(world), seed(s), lobby(hooks()) {
        std::snprintf(lobby.name, sizeof lobby.name, "%s", name);
        lobby.use_relay = false;
        lobby.reset();
    }
    GameLobbyHooks hooks() {
        GameLobbyHooks h;
        h.config = [this](const std::string& relay, bool drop_in) {
            LobbyConfig c;
            c.hello.game_id = 4;
            c.hello.build = "game-lobby-test";
            c.hello.capabilities = {{"sim:toy-1", 1, true}};
            c.default_relay = relay;
            c.drop_in = drop_in;
            c.seed = seed;
            c.open = [this](uint16_t) {
                auto t = w.net.create();
                w.names[std::to_string(seed)] = t->local_address();
                return t;
            };
            c.resolve = [this](const std::string& t, uint16_t, std::string* err) {
                auto it = w.names.find(t);
                if (it != w.names.end()) return it->second;
                if (err) *err = "cannot resolve " + t;
                return Address{};
            };
            c.lan_broadcast = LoopbackNetwork::broadcast();
            return c;
        };
        h.settings = [](GameSettings& s) { s.enhancements_off = true; };
        h.on_title = [this] { return title; };
        h.level = [this] { return at; };
        h.level_name = [](int32_t l) { return "level " + std::to_string(l); };
        h.server_override = [] { return std::optional<std::string>(""); };  // (no list: no network but the simulated one)
        h.log = [this](const std::string& l) { log.push_back(l); };
        h.now_us = [this] { return w.now; };
        h.play_start = [this](Session& s, const GameSettings& g) { session = &s, with = g, playing = true, ++starts; };
        h.play_stop = [this] { playing = false, session = nullptr, ++stops; };
        h.play_active = [this] { return playing; };
        h.play_pump = [this] {
            if (session == nullptr) return;
            session->update(w.now);
            SessionEvent e;
            while (session->poll(e)) {}
        };
        h.hold_host = [this](uint64_t us) { hold_host = us; };
        h.hold = [this](bool on) { held = on; };
        h.quiet = [this] { return !title && left == 0; };
        h.quiet_frames = [this] { return quiet; };
        h.go = [this](int32_t l) { to = l, left = load, title = true, quiet = 0; };
        h.there = [this] { return to >= 0 && at == to && left == 0 && !title; };
        h.travelling = [this] { return travelling; };
        h.travel_done = [this] { const bool d = travel_done; return travel_done = false, d; };
        h.host_level = [this] { return host_level; };
        return h;
    }
    void frame() {
        if (left > 0 && --left == 0) at = to, title = false;
        quiet = !title && left == 0 ? quiet + 1 : 0;
        lobby.frame();
    }
};

void run(World& w, std::vector<Machine*> all, int frames) {
    for (int i = 0; i < frames; ++i) {
        w.now += kStep;
        w.net.set_time(w.now);
        for (Machine* m : all) m->frame();
    }
}
bool said(const Machine& m, const std::string& part) {
    for (const std::string& l : m.log)
        if (l.find(part) != std::string::npos) return true;
    return false;
}

void test_settings() {
    GameSettings s;
    s.driver = GameSettings::kHeroes, s.drop_in = true, s.synced = true, s.independent = true;  // (independent: free's only)
    CHECK(s.bytes() == std::vector<uint8_t>({2, 1, 0, 0, 1}));
    s.room = true, s.level = 5, s.starting = true, s.go = -1;
    CHECK(s.bytes() == std::vector<uint8_t>({2, 1, 0, 0, 1, 6, 1, 0}));
    const GameSettings r = GameSettings::of(s.bytes());
    CHECK(r.room && r.level == 5 && r.starting && r.go == -1 && r.synced && !r.independent && r.drop_in);
    CHECK(GameSettings::of({3, 1, 0, 1}).independent && !GameSettings::of({3}).room && GameSettings::of({}).driver == GameSettings::kHostPad);
}

// both in the lobby before the game, the guest ready; the host on level `level`'s save
void into_lobby(World& w, Machine& host, Machine& guest, int32_t level) {
    host.lobby.open_room(level);
    run(w, {&host, &guest}, 20);
    std::snprintf(guest.lobby.address, sizeof guest.lobby.address, "%llu", static_cast<unsigned long long>(host.seed));
    guest.lobby.join_address();
    guest.lobby.room = true;
    run(w, {&host, &guest}, 60);
    CHECK(guest.lobby.lobby->state() == LobbyState::kLobby);
    CHECK(!host.lobby.start_room());  // (the guest is not ready)
    guest.lobby.lobby->set_ready(true);
    run(w, {&host, &guest}, 30);
}

void test_together() {
    World w;
    Machine a(w, 1, "Ratchet"), b(w, 2, "Clank");
    b.load = 300;  // (the guest's load is the longer)
    into_lobby(w, a, b, 7);
    GameSettings s;
    CHECK(b.lobby.settings(s) && s.level == 7 && !s.starting && s.enhancements_off && s.synced);
    CHECK(a.lobby.start_room());
    a.to = 7, a.left = a.load;  // (the menus start the host's game)
    run(w, {&a, &b}, 200);
    CHECK(b.to == 7 && b.title);                           // (at once to the level the host's game starts on)
    CHECK(a.at == 7 && a.held && a.lobby.waiting == "Clank");  // (the host's game waits, its picture shown)
    CHECK(a.starts == 0 && b.starts == 0);
    run(w, {&a, &b}, 300);
    CHECK(a.starts == 1 && b.starts == 1 && !a.held && !b.held && a.hold_host > 0);
    CHECK(a.with.bytes() == b.with.bytes() && a.with.driver == GameSettings::kHeroes && a.with.go == 7);
    CHECK(!a.lobby.room && !b.lobby.room && a.lobby.waiting.empty());
}

void test_each_own() {
    World w;
    Machine a(w, 1, "Ratchet"), b(w, 2, "Clank");
    b.load = -1;
    a.lobby.open_free = true;
    into_lobby(w, a, b, 3);
    CHECK(a.lobby.start_room());
    a.to = 3, a.left = a.load;
    run(w, {&a, &b}, 80);
    CHECK(a.starts == 1 && !a.held && a.hold_host == 0 && a.with.driver == GameSettings::kFree && !a.with.independent);
}

void test_missing() {
    World w;
    Machine a(w, 1, "Ratchet"), b(w, 2, "Clank");
    b.load = 1 << 30;
    into_lobby(w, a, b, 4);
    CHECK(a.lobby.start_room());
    a.to = 4, a.left = a.load;
    run(w, {&a, &b}, 50 * 60);
    CHECK(a.starts == 0 && a.held);
    run(w, {&a, &b}, 15 * 60);
    CHECK(a.starts == 1 && !a.held && said(a, "Clank is not there after 60 s"));
    CHECK(b.lobby.lobby->state() == LobbyState::kEnded);
    // left behind: once there, in again the same way, by itself
    b.travel_done = true;
    run(w, {&a, &b}, 120);
    CHECK(b.lobby.rejoin == 1 && b.lobby.lobby->state() == LobbyState::kRunning && b.starts == 1);
}

void test_open_this_game() {
    World w;
    Machine a(w, 1, "Ratchet");
    a.title = false, a.at = 2;
    a.lobby.open_this_game();
    run(w, {&a}, 30);
    CHECK(a.starts == 1 && a.with.drop_in && !a.with.room && !a.lobby.open_now);
    a.lobby.lobby->leave(w.now);
    run(w, {&a}, 5);
    CHECK(!a.playing);
    std::snprintf(a.lobby.address, sizeof a.lobby.address, "nowhere");
    a.lobby.join_address();
    CHECK(a.lobby.last_event == "cannot resolve nowhere" && a.lobby.rejoin == 0);
}

}  // namespace

int main() {
    test_settings();
    test_together();
    test_each_own();
    test_missing();
    test_open_this_game();
    return finish("game_lobby");
}
