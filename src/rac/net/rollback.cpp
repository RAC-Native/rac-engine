// rac::net's rollback (rollback.h).
#include "rollback.h"

#include <algorithm>
#include <cstring>

namespace rac::net {

namespace {
LockstepConfig lockstep_config(const RollbackConfig& c) {
    LockstepConfig l;
    l.input_size = c.input_size;
    l.delay = c.delay;
    l.checksum_interval = c.checksum_interval;
    l.lead = c.delay + c.max_prediction;  // (own input may run ahead of the confirmations by the prediction window)
    return l;
}
}  // namespace

Rollback::Rollback(Session& session, RollbackGame& game, RollbackConfig config)
    : lockstep_(session, lockstep_config(config)), game_(game), config_(config) {
    if (config_.max_prediction == 0) error_ = "max_prediction is 1 at least (0: use Lockstep)";
    if (lockstep_.local_count() == 0) error_ = "rollback needs a player on this machine (a dedicated host uses Lockstep)";
    last_confirmed_.assign(lockstep_.slot_count() * config_.input_size, 0);
}

bool Rollback::submit(const void* inputs) {
    const uint32_t t = lockstep_.input_tick();
    if (!valid() || !lockstep_.submit(inputs)) return false;
    const auto* p = static_cast<const uint8_t*>(inputs);
    local_[t].assign(p, p + lockstep_.local_count() * config_.input_size);
    return true;
}

void Rollback::inputs_for(uint32_t t, std::vector<uint8_t>& out) const {
    auto c = confirmed_in_.find(t);
    if (t < confirmed_ && c != confirmed_in_.end()) {
        out = c->second;
        return;
    }
    out = last_confirmed_;  // remote players: as they last were
    const size_t n = config_.input_size;
    const auto& slots = lockstep_.local_slots();
    auto own = local_.find(t);
    for (size_t i = 0; i < slots.size(); ++i) {
        uint8_t* dst = out.data() + slots[i] * n;
        if (own != local_.end())
            std::memcpy(dst, own->second.data() + i * n, n);
        else
            std::memset(dst, 0, n);  // (ticks below the delay: zeros everywhere)
    }
}

void Rollback::step_one() {
    std::vector<uint8_t> in;
    inputs_for(tick_, in);
    game_.save(saved_[tick_]);
    game_.step(in.data());
    hashes_[tick_] = game_.hash();
    if (tick_ >= confirmed_) {
        ++stats_.predicted;
        used_[tick_] = std::move(in);
    }
    ++tick_;
}

bool Rollback::advance() {
    if (!valid()) return false;
    const bool own_known = tick_ < config_.delay || local_.count(tick_) || tick_ < confirmed_;
    if (tick_ >= confirmed_ + config_.max_prediction || !own_known) {
        ++stats_.stalls;
        return false;
    }
    step_one();
    report_and_trim();
    return true;
}

void Rollback::update(uint64_t now) {
    lockstep_.update(now);
    if (!valid()) return;
    uint32_t first_wrong = UINT32_MAX;
    std::vector<uint8_t> in;
    while (lockstep_.advance(in)) {
        const uint32_t t = confirmed_++;
        if (t < tick_) {
            auto u = used_.find(t);
            if (u != used_.end() && u->second != in && first_wrong == UINT32_MAX) first_wrong = t;
        }
        last_confirmed_ = in;
        confirmed_in_[t] = std::move(in);
    }
    if (first_wrong != UINT32_MAX) {
        const uint32_t target = tick_;
        game_.load(saved_.at(first_wrong));
        tick_ = first_wrong;
        ++stats_.rollbacks;
        stats_.deepest = std::max(stats_.deepest, target - first_wrong);
        stats_.resimulated += target - first_wrong;
        while (tick_ < target) step_one();
    }
    report_and_trim();
}

void Rollback::report_and_trim() {
    // a tick below both confirmed_ and tick_ was stepped with its real inputs (or rolled back and stepped again): final
    while (reported_ < confirmed_ && reported_ < tick_) {
        if (lockstep_.checksum_due(reported_)) lockstep_.report_checksum(reported_, hashes_.at(reported_));
        ++reported_;
    }
    const uint32_t keep = std::min(confirmed_, tick_);  // the oldest state a rollback can need
    saved_.erase(saved_.begin(), saved_.lower_bound(keep));
    used_.erase(used_.begin(), used_.lower_bound(keep));
    hashes_.erase(hashes_.begin(), hashes_.lower_bound(reported_));
    confirmed_in_.erase(confirmed_in_.begin(), confirmed_in_.lower_bound(keep));
    local_.erase(local_.begin(), local_.lower_bound(keep));
}

}  // namespace rac::net
