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
    l.forward_early = c.forward_early;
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
    out = last_confirmed_;  // remote players: as they last were, or as known early
    const size_t n = config_.input_size;
    const auto& slots = lockstep_.local_slots();
    for (size_t s = 0; s < lockstep_.slot_count(); ++s) {
        if (std::find(slots.begin(), slots.end(), s) != slots.end()) continue;
        for (uint32_t u = t + 1; u-- > confirmed_;)  // (the latest known at or before t)
            if (const uint8_t* rec = lockstep_.early(u, s)) {
                std::memcpy(out.data() + s * n, rec, n);
                break;
            }
    }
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

int Rollback::steps(uint64_t now) const {
    if (!lockstep_.clock_synced()) return 1;
    const double a = ahead(now);
    return a > 1.0 ? 0 : a < -1.0 ? 2 : 1;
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
    // an early record that differs from what an unconfirmed tick was stepped with: wrong from there (and the ticks after it
    // were predicted from what is now known better)
    bool early_wrong = false;
    const size_t n = config_.input_size;
    const auto& mine = lockstep_.local_slots();
    for (auto u = used_.lower_bound(confirmed_); u != used_.end() && u->first < tick_ && u->first < first_wrong; ++u)
        for (size_t s = 0; s < lockstep_.slot_count(); ++s) {
            if (std::find(mine.begin(), mine.end(), s) != mine.end()) continue;
            const uint8_t* rec = lockstep_.early(u->first, s);
            if (rec && std::memcmp(rec, u->second.data() + s * n, n) != 0) {
                first_wrong = u->first;
                early_wrong = true;
                break;
            }
        }
    if (early_wrong) ++stats_.early_corrections;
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
