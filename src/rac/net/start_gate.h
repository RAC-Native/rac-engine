#pragma once
// rac/net/start_gate.h - a start together after a lobby (docs/online.md section 9.28). Session::start tells every member at
// once, but the machines then load for different times. The gate says when all are there: each member says here() once it has
// loaded and can wait, and the host opens the gate when every member of the start has, or after a time limit, so that one
// machine that never arrives does not hold the others for ever. What "here" is (a level loaded, a quiet frame) and what is
// done once it opens (a state transfer, a Lockstep) are the game's.
//
//   cfg: the session's Hello must require kCapabilityStartGate. Make it at kStarted, on every member.
//   StartGate gate(session, {});
//   each frame, with the session's events:  if (gate.on_event(e)) continue;   gate.update(now);
//   loaded: gate.here();   while (!gate.open()) wait, showing gate.missing();
//   then gate.missing(): the members that were not there in time (empty when all were)
//
// Who joins the running game (drop-in) is not waited for. A member that leaves is no longer waited for.
#include <cstdint>
#include <string>
#include <vector>

#include "session.h"

namespace rac::net {

struct StartGateConfig {
    uint64_t limit_us = 60'000'000;  // from the first member there: the gate opens without the others. 0: no limit
};

class StartGate {
public:
    StartGate(Session& session, StartGateConfig config);
    bool valid() const { return error_.empty(); }
    const std::string& error() const { return error_; }

    void here() { own_here_ = true; }  // this machine is there (said once, at the next update)
    bool is_here() const { return own_here_; }
    bool open() const { return open_; }
    // the members of the start not there yet; once open, those left behind. A guest's is the host's last word
    const std::vector<uint8_t>& missing() const { return missing_; }

    bool on_event(const SessionEvent& e);  // true: the gate's own message (the game skips it)
    void update(uint64_t now_us);

private:
    void arrived(uint8_t member);

    Session& session_;
    StartGateConfig config_;
    std::string error_;
    bool host_;
    bool own_here_ = false, own_said_ = false;
    bool open_ = false, dirty_ = true;
    size_t expected_ = 0;       // the members of the start still in the session
    uint64_t first_us_ = 0;     // the host's: when the first member was there
    std::vector<uint8_t> missing_;
};

}  // namespace rac::net
