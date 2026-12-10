// rac::net's dedicated host (dedicated.h).
#include "dedicated.h"

#include "crypto.h"

namespace rac::net {

DedicatedHost::DedicatedHost(DedicatedConfig config) : config_(std::move(config)), rng_(config_.seed) {
    config_.session.local_names.clear();
    open_lobby();
}

void DedicatedHost::open_lobby() {
    lockstep_.reset();
    session_.reset();
    ready_ = false;
    std::unique_ptr<Transport> t = config_.open ? config_.open() : nullptr;
    if (!t) {
        state_ = State::kFailed;
        error_ = "no transport (the port is taken?)";
        log("failed: " + error_);
        return;
    }
    session_ = Session::host(std::move(t), config_.session);
    if (!session_->valid()) {
        state_ = State::kFailed;
        error_ = session_->error();
        log("failed: " + error_);
        return;
    }
    state_ = State::kLobby;
    const Address at = session_->endpoint().transport().local_address();
    log(at.family == Address::Family::kNone ? "lobby open (its address comes from the relay)" : "lobby open at " + at.to_string());
}

bool DedicatedHost::poll_log(std::string& line) {
    if (log_.empty()) return false;
    line = std::move(log_.front());
    log_.pop_front();
    return true;
}

void DedicatedHost::update(uint64_t now) {
    if (state_ == State::kFailed) return;
    if (state_ == State::kRunning) {
        lockstep_->update(now);
        SessionEvent e;
        while (lockstep_->poll(e))
            if (e.kind == SessionEvent::Kind::kMemberLeft) log("member " + std::to_string(e.member) + " left");
        uint32_t tick;
        uint8_t member;
        while (lockstep_->poll_desync(tick, member))
            log("desync at tick " + std::to_string(tick) + ": member " + std::to_string(member));
        if (session_->roster().players.empty() || session_->ended()) {
            log("game " + std::to_string(games_) + " over at tick " + std::to_string(lockstep_->tick()));
            open_lobby();
        }
        return;
    }
    session_->update(now);
    SessionEvent e;
    while (session_->poll(e)) {
        if (e.kind == SessionEvent::Kind::kMemberLeft) log("member " + std::to_string(e.member) + " left");
        if (e.kind == SessionEvent::Kind::kRosterChanged)
            log("lobby: " + std::to_string(session_->roster().players.size()) + " player(s)");
    }
    if (session_->ended()) {
        open_lobby();
        return;
    }
    const Roster& r = session_->roster();
    bool all = r.players.size() >= config_.min_players;
    for (const SessionPlayer& p : r.players) all = all && p.ready;
    if (!all) {
        ready_ = false;
        return;
    }
    if (!ready_) {
        ready_ = true;
        ready_since_ = now;
        log("everyone ready: starting in " + std::to_string(config_.start_delay_us / 1000) + " ms");
    }
    if (now - ready_since_ < config_.start_delay_us) return;
    uint64_t seed = 0;
    if (config_.seed) {
        rng_ += 0x9e3779b97f4a7c15ULL;
        seed = rng_;
    } else {
        crypto::random_bytes(&seed, sizeof seed);
    }
    if (!session_->start(seed)) return;
    lockstep_ = std::make_unique<Lockstep>(*session_, config_.lockstep);
    if (!lockstep_->valid()) {
        log("cannot run lockstep: " + lockstep_->error());
        state_ = State::kFailed;
        error_ = lockstep_->error();
        return;
    }
    ++games_;
    state_ = State::kRunning;
    log("game " + std::to_string(games_) + " started with " + std::to_string(r.players.size()) + " player(s)");
}

}  // namespace rac::net
