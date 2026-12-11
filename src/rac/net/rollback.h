#pragma once
// rac/net/rollback.h - rollback on top of lockstep (docs/online.md section 9.16; phase N6): a player's own input acts at
// once, the others' are predicted, and when the real inputs arrive and differ the game goes back to the last state it is
// sure of and simulates again to the present, within one frame.
//
//   - The confirmed stream is Lockstep's (9.11): the host completes each tick with every player's record, so every machine
//     ends up stepping every tick with the same inputs, and checksums are taken only on ticks stepped with confirmed inputs.
//   - Prediction: a remote player's record for a tick not yet confirmed is the latest record of theirs known here: one the
//     host forwarded early (LockstepConfig::forward_early), else their last confirmed one (players hold buttons); this
//     machine's own records are always the real ones. An early record that differs from what a tick was stepped with
//     rolls back at once, without waiting for the confirmation.
//   - The game implements RollbackGame: save (its whole simulation state), load, step (every slot's record for one tick),
//     hash. Rollback saves before each tick it steps, keeps the states back to the oldest unconfirmed tick, and loads one
//     when a confirmation differs from what was predicted.
//   - Limits: at most max_prediction ticks are simulated past the last confirmed one (then advance() waits, as lockstep
//     would); a small delay (0 .. 2) still helps, since each tick of delay is a tick nobody has to predict.
//
//   Rollback rb(session, game, {input_size, delay, max_prediction});
//   each frame: rb.update(now);
//               while (rb.needs_input()) rb.submit(local inputs, by local index);
//               for (int k = rb.steps(now); k > 0; --k) rb.advance();   (render the state, which may be predicted)
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "lockstep.h"

namespace rac::net {

class RollbackGame {
public:
    virtual ~RollbackGame() = default;
    virtual void save(std::vector<uint8_t>& state) = 0;         // the simulation's whole state (render state need not be)
    virtual void load(const std::vector<uint8_t>& state) = 0;   // back to a saved state exactly
    virtual void step(const uint8_t* inputs) = 0;               // one tick: slot_count() records of input_size, by slot
    virtual uint64_t hash() = 0;                                // of the simulation state (desync detection)
};

struct RollbackConfig {
    size_t input_size = 0;
    uint32_t delay = 1;               // as lockstep's; 0 is allowed
    uint32_t max_prediction = 8;      // ticks simulated past the last confirmed one, at most
    uint32_t checksum_interval = 60;  // as lockstep's
    bool forward_early = true;        // as lockstep's (the host's choice): predictions from records known before their tick
                                      // is complete, and a rollback as soon as one differs from what was stepped
};

struct RollbackStats {
    uint64_t rollbacks = 0;     // confirmations that differed from the prediction
    uint64_t resimulated = 0;   // ticks stepped again
    uint64_t predicted = 0;     // ticks stepped with a prediction
    uint64_t stalls = 0;        // advance() calls that had to wait
    uint32_t deepest = 0;       // the most ticks gone back at once
    uint64_t early_corrections = 0;  // rollbacks started by an early record (before the tick's confirmation)
};

class Rollback {
public:
    Rollback(Session& session, RollbackGame& game, RollbackConfig config);
    bool valid() const { return error_.empty() && lockstep_.valid(); }
    const std::string& error() const { return error_.empty() ? lockstep_.error() : error_; }

    uint32_t tick() const { return tick_; }            // the next tick advance() steps (the ticks below are simulated)
    uint32_t confirmed() const { return confirmed_; }  // the ticks below are known with every player's real input
    size_t slot_count() const { return lockstep_.slot_count(); }
    size_t local_count() const { return lockstep_.local_count(); }

    // true once per tick: input is sampled for tick() + delay, when it is played (lockstep would take it up to the whole
    // prediction window early, which would hide the prediction instead of doing it)
    bool needs_input() const { return lockstep_.needs_input() && lockstep_.input_tick() <= tick_ + config_.delay; }
    uint32_t input_tick() const { return lockstep_.input_tick(); }
    bool submit(const void* inputs);  // this machine's players' records for input_tick(), by local index

    // steps the next tick (predicting where it must); false: max_prediction ahead of the confirmations, or this
    // machine's input for it not submitted yet
    bool advance();
    // the network; then the new confirmations: a rollback and a resimulation to tick() when a prediction was wrong
    void update(uint64_t now_us);

    // Time sync: how many ticks this machine is ahead of the session's clock (Lockstep::clock_ticks; negative: behind), and
    // how many advance() calls this frame should make to stay on it: 1 normally, 0 (wait a frame) when more than a tick
    // ahead, 2 (catch up) when more than a tick behind. A machine whose clock runs fast then waits a frame now and then
    // instead of running into the prediction window and stalling there; a slow one catches up.
    double ahead(uint64_t now_us) const { return static_cast<double>(tick_) - lockstep_.clock_ticks(now_us); }
    int steps(uint64_t now_us) const;

    bool poll(SessionEvent& out) { return lockstep_.poll(out); }
    bool poll_desync(uint32_t& tick, uint8_t& member) { return lockstep_.poll_desync(tick, member); }
    const RollbackStats& stats() const { return stats_; }
    Lockstep& lockstep() { return lockstep_; }

private:
    void inputs_for(uint32_t t, std::vector<uint8_t>& out) const;
    void step_one();
    void report_and_trim();

    Lockstep lockstep_;
    RollbackGame& game_;
    RollbackConfig config_;
    std::string error_;
    uint32_t tick_ = 0, confirmed_ = 0, reported_ = 0;
    std::map<uint32_t, std::vector<uint8_t>> confirmed_in_;  // confirmed records of ticks not yet stepped or still kept
    std::map<uint32_t, std::vector<uint8_t>> used_;          // what each unconfirmed stepped tick was stepped with
    std::map<uint32_t, std::vector<uint8_t>> saved_;         // the state before tick t, from the oldest unconfirmed
    std::map<uint32_t, uint64_t> hashes_;                    // the state's hash after tick t (until reported)
    std::map<uint32_t, std::vector<uint8_t>> local_;         // this machine's records by tick (until confirmed)
    std::vector<uint8_t> last_confirmed_;                    // the prediction's base: the last confirmed tick's records
    RollbackStats stats_;
};

}  // namespace rac::net
