// rac::net's StartGate (start_gate.h): service message type 31 on the Session (online.md section 9.28).
//   guest -> host, reliable: empty: this member is there
//   host -> guests, reliable: u8 open, u8 count, the members missing
#include "start_gate.h"

#include <algorithm>

#include "wire.h"

namespace rac::net {

StartGate::StartGate(Session& session, StartGateConfig config) : session_(session), config_(config), host_(session.is_host()) {
    bool required = false;
    for (const Capability& c : session_.endpoint().config().hello.capabilities)
        required = required || (c.id == kCapabilityStartGate && c.required);
    if (!required) error_ = "the session's Hello must require engine.start_gate";
    for (const SessionPlayer& p : session_.roster().players)
        if (std::find(missing_.begin(), missing_.end(), p.member) == missing_.end()) missing_.push_back(p.member);
    std::sort(missing_.begin(), missing_.end());
}

bool StartGate::not_missing(uint8_t member) {
    const auto it = std::find(missing_.begin(), missing_.end(), member);
    if (it == missing_.end()) return false;
    missing_.erase(it);
    dirty_ = true;
    return true;
}

bool StartGate::on_event(const SessionEvent& e) {
    if (host_ && !open_ && e.kind == SessionEvent::Kind::kMemberLeft) {
        not_missing(e.member);
        return false;
    }
    if (e.kind != SessionEvent::Kind::kMessage || e.type != kStartGateMessageType) return false;
    if (!valid() || open_) return true;
    if (host_) {
        if (e.data.empty() && not_missing(e.member)) any_here_ = true;
        return true;
    }
    if (e.member != kHostMember) return true;
    Reader r(e.data.data(), e.data.size());
    const uint8_t open = r.u8(), n = r.u8();
    std::vector<uint8_t> missing;
    for (uint8_t i = 0; i < n && r.ok(); ++i) missing.push_back(r.u8());
    if (!r.ok() || r.left() != 0 || open > 1) return true;
    missing_ = std::move(missing);
    open_ = open != 0;
    return true;
}

void StartGate::update(uint64_t now_us) {
    if (!valid() || open_ || session_.ended() || session_.member() == kNoMember) return;
    if (own_here_ && !own_said_) {
        if (host_) {
            not_missing(session_.member());  // (it may have no player of its own)
            own_said_ = any_here_ = true;
        } else {
            own_said_ = session_.send(kHostMember, Channel::kReliable, kStartGateMessageType, nullptr, 0);
        }
    }
    if (!host_) return;
    if (any_here_ && !timing_) {
        timing_ = true;
        first_us_ = now_us;
    }
    // (never before the host itself is there: what follows is its state)
    if (own_said_ && (missing_.empty() || (config_.limit_us != 0 && now_us - first_us_ >= config_.limit_us))) open_ = dirty_ = true;
    if (!dirty_) return;
    dirty_ = false;
    std::vector<uint8_t> body;
    Writer w(body);
    w.u8(open_ ? 1 : 0);
    w.u8(static_cast<uint8_t>(missing_.size()));
    for (uint8_t m : missing_) w.u8(m);
    session_.send(kAllMembers, Channel::kReliable, kStartGateMessageType, body.data(), body.size());
}

}  // namespace rac::net
