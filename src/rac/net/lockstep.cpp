// rac::net's Lockstep (lockstep.h): service message types 16 .. 19 on the Session (online.md section 9.11).
#include "lockstep.h"

#include <algorithm>
#include <cstring>

namespace rac::net {

namespace {

enum : uint32_t {
    kGuestInputs = 16,  // guest -> host, unreliable: u32 the first complete tick it lacks, u32 first, u16 count, records
    kHostInputs = 17,   // host -> guest, unreliable: u32 the first of its ticks the host lacks, u32 first, u16 count, ticks
    kChecksum = 18,     // guest -> host, reliable: u32 tick, u64 hash
    kDesync = 19,       // host -> guests, reliable: u32 tick, u8 member
};
constexpr uint32_t kAhead = 4096;  // ticks accepted ahead of the first one missing (more: a broken or hostile peer)

}  // namespace

Lockstep::Lockstep(Session& session, LockstepConfig config) : session_(session), config_(config), host_(session.is_host()) {
    const Roster& r = session_.roster();
    if (r.phase != Roster::Phase::kRunning) error_ = "the session has not started";
    if (config_.input_size == 0 || config_.input_size > 255) error_ = "input_size is 1 .. 255";
    bool required = false;
    for (const Capability& c : session_.endpoint().config().hello.capabilities)
        required = required || (c.id == kCapabilityLockstep && c.required);
    if (!required) error_ = "the session's Hello must require engine.lockstep";
    for (const SessionPlayer& p : r.players) slots_ = std::max<size_t>(slots_, p.slot + 1u);
    if (slots_ * config_.input_size + 16 > kMaxMessageSize) error_ = "a tick's inputs do not fit one message";
    for (const SessionPlayer* p : r.of_member(session_.member())) local_slots_.push_back(p->slot);
    if (local_slots_.empty() && !host_) error_ = "this machine has no player in the table";
    if (config_.lead < config_.delay) config_.lead = config_.delay;
    if (!error_.empty()) return;
    // ticks below the delay: zero inputs, the same everywhere
    for (uint32_t t = 0; t < config_.delay; ++t) complete_[t].assign(slots_ * config_.input_size, 0);
    complete_upto_ = input_tick_ = host_acked_ = config_.delay;
    if (host_) {
        std::vector<uint8_t> members;
        for (const SessionPlayer& p : r.players)
            if (p.member != kHostMember && std::find(members.begin(), members.end(), p.member) == members.end())
                members.push_back(p.member);
        for (uint8_t m : members) {
            Remote rm;
            rm.member = m;
            for (const SessionPlayer* p : r.of_member(m)) rm.slots.push_back(p->slot);
            rm.next_needed = rm.acked = config_.delay;
            remotes_.push_back(std::move(rm));
        }
    }
}

bool Lockstep::submit(const void* inputs) {
    if (!valid() || !needs_input()) return false;
    const auto* p = static_cast<const uint8_t*>(inputs);
    own_[input_tick_].assign(p, p + local_slots_.size() * config_.input_size);
    ++input_tick_;
    if (host_) host_complete();
    return true;
}

void Lockstep::host_complete() {
    const size_t n = config_.input_size;
    for (;;) {
        const uint32_t t = complete_upto_;
        auto own = own_.find(t);
        if (own == own_.end() && !local_slots_.empty()) return;  // (a dedicated host has no records of its own)
        bool someone = !local_slots_.empty();
        for (const Remote& rm : remotes_) {
            if (rm.gone && t >= rm.gone_from) continue;
            if (rm.inputs.find(t) == rm.inputs.end()) return;
            someone = true;
        }
        if (!someone) return;  // (a dedicated host whose guests are all gone)
        std::vector<uint8_t> all(slots_ * n, 0);
        for (size_t i = 0; i < local_slots_.size(); ++i)
            std::memcpy(all.data() + local_slots_[i] * n, own->second.data() + i * n, n);
        if (remotes_.empty() && local_slots_.empty()) return;  // (a dedicated host alone: nothing to complete)
        for (const Remote& rm : remotes_) {
            if (rm.gone && t >= rm.gone_from) continue;  // (zero inputs from the tick the host chose)
            const std::vector<uint8_t>& in = rm.inputs.at(t);
            for (size_t i = 0; i < rm.slots.size(); ++i) std::memcpy(all.data() + rm.slots[i] * n, in.data() + i * n, n);
        }
        complete_[t] = std::move(all);
        ++complete_upto_;
    }
}

bool Lockstep::advance(std::vector<uint8_t>& inputs) {
    if (!valid()) return false;
    auto it = complete_.find(tick_);
    if (it == complete_.end()) {
        ++stats_.stalls;
        return false;
    }
    inputs = it->second;
    ++tick_;
    trim();
    return true;
}

void Lockstep::report_checksum(uint32_t tick, uint64_t hash) {
    if (!valid() || !checksum_due(tick)) return;
    if (!host_) {
        std::vector<uint8_t> body;
        Writer w(body);
        w.u32(tick);
        w.u64(hash);
        session_.send(kHostMember, Channel::kReliable, kChecksum, body.data(), body.size());
        return;
    }
    host_hashes_[tick] = hash;
    auto it = guest_hashes_.find(tick);
    if (it == guest_hashes_.end()) return;
    for (auto [member, h] : it->second)
        if (h != hash) {
            desyncs_.push_back({tick, member});
            std::vector<uint8_t> body;
            Writer w(body);
            w.u32(tick);
            w.u8(member);
            session_.send(kAllMembers, Channel::kReliable, kDesync, body.data(), body.size());
        }
    guest_hashes_.erase(it);
}

bool Lockstep::poll_desync(uint32_t& tick, uint8_t& member) {
    if (desyncs_.empty()) return false;
    tick = desyncs_.front().first;
    member = desyncs_.front().second;
    desyncs_.pop_front();
    return true;
}

bool Lockstep::poll(SessionEvent& out) {
    if (events_.empty()) return false;
    out = std::move(events_.front());
    events_.pop_front();
    return true;
}

void Lockstep::update(uint64_t now) {
    session_.update(now);
    SessionEvent e;
    while (session_.poll(e)) {
        if (e.kind == SessionEvent::Kind::kMessage && e.type >= kFirstServiceMessageType &&
            e.type <= kLastServiceMessageType) {
            if (valid()) on_message(e);
            continue;
        }
        if (e.kind == SessionEvent::Kind::kMemberLeft && host_) {
            for (Remote& rm : remotes_)
                if (rm.member == e.member && !rm.gone) {
                    rm.gone = true;
                    rm.gone_from = rm.next_needed;  // (what it sent is kept; from its first missing tick: zeros)
                }
            host_complete();
        }
        events_.push_back(std::move(e));
    }
    if (valid() && !session_.ended()) send_inputs();
}

void Lockstep::on_message(const SessionEvent& e) {
    ++stats_.messages_received;
    Reader r(e.data.data(), e.data.size());
    const size_t n = config_.input_size;
    if (host_ && e.type == kGuestInputs) {
        auto rm = std::find_if(remotes_.begin(), remotes_.end(), [&](const Remote& x) { return x.member == e.member; });
        if (rm == remotes_.end() || rm->gone) return;
        const uint32_t acked = r.u32();  // (a dedicated host compares hashes among guests: report_checksum below)
        const uint32_t first = r.u32();
        const uint16_t count = r.u16();
        const size_t each = rm->slots.size() * n;
        if (!r.ok() || r.left() != count * each) return;
        rm->acked = std::max(rm->acked, std::min(acked, complete_upto_));
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t t = first + i;
            const uint8_t* rec = r.take(each);
            if (t < rm->next_needed || t > rm->next_needed + kAhead || rm->inputs.count(t)) continue;
            rm->inputs[t].assign(rec, rec + each);
        }
        while (rm->inputs.count(rm->next_needed)) ++rm->next_needed;
        host_complete();
    } else if (!host_ && e.type == kHostInputs && e.member == kHostMember) {
        const uint32_t acked = r.u32();
        const uint32_t first = r.u32();
        const uint16_t count = r.u16();
        const size_t each = slots_ * n;
        if (!r.ok() || r.left() != count * each) return;
        host_acked_ = std::max(host_acked_, std::min(acked, input_tick_));
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t t = first + i;
            const uint8_t* rec = r.take(each);
            if (t < complete_upto_ || t > complete_upto_ + kAhead || complete_.count(t)) continue;
            complete_[t].assign(rec, rec + each);
        }
        while (complete_.count(complete_upto_)) ++complete_upto_;
    } else if (host_ && e.type == kChecksum) {
        const uint32_t tick = r.u32();
        const uint64_t hash = r.u64();
        if (!r.ok() || !checksum_due(tick)) return;
        auto own = host_hashes_.find(tick);
        if (local_slots_.empty()) {
            // a dedicated host: once every live guest has reported, the members whose hash is not the majority's (on a
            // tie, every member) are named
            auto& seen = guest_hashes_[tick];
            seen.push_back({e.member, hash});
            size_t live = 0;
            for (const Remote& rm : remotes_) live += !rm.gone;
            if (seen.size() < live) return;
            std::map<uint64_t, size_t> votes;
            for (auto& [m, h] : seen) ++votes[h];
            if (votes.size() > 1) {
                size_t best = 0, at_best = 0;
                uint64_t majority = 0;
                for (auto& [h, n] : votes) {
                    if (n > best) {
                        best = n;
                        majority = h;
                        at_best = 1;
                    } else if (n == best) {
                        ++at_best;
                    }
                }
                for (auto& [m, h] : seen) {
                    if (at_best == 1 && h == majority) continue;
                    desyncs_.push_back({tick, m});
                    std::vector<uint8_t> body;
                    Writer w(body);
                    w.u32(tick);
                    w.u8(m);
                    session_.send(kAllMembers, Channel::kReliable, kDesync, body.data(), body.size());
                }
            }
            guest_hashes_.erase(tick);
        } else if (own == host_hashes_.end()) {
            guest_hashes_[tick].push_back({e.member, hash});
        } else if (own->second != hash) {
            desyncs_.push_back({tick, e.member});
            std::vector<uint8_t> body;
            Writer w(body);
            w.u32(tick);
            w.u8(e.member);
            session_.send(kAllMembers, Channel::kReliable, kDesync, body.data(), body.size());
        }
    } else if (!host_ && e.type == kDesync && e.member == kHostMember) {
        const uint32_t tick = r.u32();
        const uint8_t member = r.u8();
        if (r.ok()) desyncs_.push_back({tick, member});
    }
}

void Lockstep::send_inputs() {
    const size_t n = config_.input_size;
    std::vector<uint8_t> body;
    if (!host_) {
        // this machine's records from the first the host lacks, as many as fit
        const size_t each = local_slots_.size() * n;
        const uint32_t room = static_cast<uint32_t>((kMaxMessageSize - 10) / each);
        const uint32_t first = host_acked_;
        const uint32_t count = std::min(input_tick_ - first, room);
        Writer w(body);
        w.u32(complete_upto_);
        w.u32(first);
        w.u16(static_cast<uint16_t>(count));
        for (uint32_t t = first; t < first + count; ++t) {
            const std::vector<uint8_t>& rec = own_.at(t);
            w.bytes(rec.data(), rec.size());
        }
        if (session_.send(kHostMember, Channel::kUnreliable, kGuestInputs, body.data(), body.size())) ++stats_.messages_sent;
        return;
    }
    const size_t each = slots_ * n;
    const uint32_t room = static_cast<uint32_t>((kMaxMessageSize - 10) / each);
    for (const Remote& rm : remotes_) {
        if (rm.gone) continue;
        body.clear();
        const uint32_t first = rm.acked;
        const uint32_t count = std::min(complete_upto_ - first, room);
        Writer w(body);
        w.u32(rm.next_needed);
        w.u32(first);
        w.u16(static_cast<uint16_t>(count));
        for (uint32_t t = first; t < first + count; ++t) {
            const std::vector<uint8_t>& rec = complete_.at(t);
            w.bytes(rec.data(), rec.size());
        }
        if (session_.send(rm.member, Channel::kUnreliable, kHostInputs, body.data(), body.size())) ++stats_.messages_sent;
    }
}

void Lockstep::trim() {
    // keep what may still be sent or simulated
    uint32_t keep_complete = tick_;
    if (host_)
        for (const Remote& rm : remotes_)
            if (!rm.gone) keep_complete = std::min(keep_complete, rm.acked);
    complete_.erase(complete_.begin(), complete_.lower_bound(keep_complete));
    const uint32_t keep_own = host_ ? complete_upto_ : host_acked_;
    own_.erase(own_.begin(), own_.lower_bound(keep_own));
    for (Remote& rm : remotes_) rm.inputs.erase(rm.inputs.begin(), rm.inputs.lower_bound(complete_upto_));
    // (the last 64 hashes each way: a guest's report later than that is not compared)
    while (host_hashes_.size() > 64) host_hashes_.erase(host_hashes_.begin());
    while (guest_hashes_.size() > 64) guest_hashes_.erase(guest_hashes_.begin());
}

}  // namespace rac::net
