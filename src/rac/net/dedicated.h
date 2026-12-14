#pragma once
// rac/net/dedicated.h - a dedicated host (docs/online.md section 9.14): a Session host with no player of its own that
// anyone can run (the rac-net-server program, or a game's own "host without playing"). It opens a lobby, starts the game
// once enough players are in and all of them are ready, runs Lockstep's host side (it completes and relays every tick and
// compares the guests' hashes), and opens a fresh lobby when the game is over (every guest gone).
//
//   DedicatedHost server(config);   each loop: server.update(now); while (server.poll_log(line)) print(line);
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>

#include "lockstep.h"
#include "session.h"

namespace rac::net {

struct DedicatedConfig {
    // the lobby's: local_names stays empty; the Hello must require engine.lockstep and should require the game's sim:<id>
    SessionConfig session;
    LockstepConfig lockstep;
    uint8_t min_players = 2;
    uint64_t start_delay_us = 2'000'000;  // everyone ready and enough players for this long: the game starts
    // a fresh transport for each lobby (the same port again); null: the host cannot go on
    std::function<std::unique_ptr<Transport>()> open;
    uint64_t seed = 0;  // 0: each game's seed from the OS's random source
};

class DedicatedHost {
public:
    enum class State { kLobby, kRunning, kFailed };
    explicit DedicatedHost(DedicatedConfig config);
    State state() const { return state_; }
    const std::string& error() const { return error_; }

    void update(uint64_t now_us);
    bool poll_log(std::string& line);  // what happened, a line each, for the console

    Session* session() { return session_.get(); }
    Lockstep* lockstep() { return lockstep_.get(); }
    uint32_t games() const { return games_; }  // games started so far

private:
    void open_lobby();
    void log(std::string line) { log_.push_back(std::move(line)); }

    DedicatedConfig config_;
    State state_ = State::kLobby;
    std::string error_;
    std::unique_ptr<Session> session_;
    std::unique_ptr<Lockstep> lockstep_;
    std::deque<std::string> log_;
    uint64_t ready_since_ = 0, rng_ = 0;
    bool ready_ = false;
    uint32_t games_ = 0;
};

}  // namespace rac::net
