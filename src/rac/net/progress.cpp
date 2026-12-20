// rac::net's Progress (progress.h): service message types 24 .. 27 on the Session (online.md section 9.21).
#include "progress.h"

#include <algorithm>

#include "wire.h"

namespace rac::net {

namespace {

enum : uint32_t {
    kReport = 24,  // guest -> host, reliable: u16 count, per event: varint kind, varint id, varint value
    kEvents = 25,  // host -> members, reliable: the same body, the events that changed the host's state (merged values)
    kAsk = 26,     // guest -> host, reliable: empty; the host answers with its state (kEvents) then kSynced
    kSynced = 27,  // host -> the guest that asked, reliable: u32 the log's length
};
// a message's events: the worst event is 3 + 5 + 10 bytes of varints
constexpr uint64_t kAnswerEveryUs = 1'000'000;  // a member's asks: the first at once, then one answer a second (it is the whole state)
constexpr size_t kPerMessage = (kMaxMessageSize - 2) / 18;

bool read_events(const SessionEvent& e, std::vector<ProgressEvent>& out) {
    Reader r(e.data.data(), e.data.size());
    const uint16_t n = r.u16();
    if (!r.ok() || n > kPerMessage) return false;
    out.clear();
    for (uint16_t i = 0; i < n; ++i) {
        ProgressEvent ev;
        const uint64_t kind = r.varint(), id = r.varint();
        ev.value = r.varint();
        if (!r.ok() || kind > 0xffff || id > 0xffffffffu) return false;
        ev.kind = static_cast<uint16_t>(kind);
        ev.id = static_cast<uint32_t>(id);
        out.push_back(ev);
    }
    return r.ok() && r.left() == 0;
}

}  // namespace

Progress::Progress(Session& session, ProgressConfig config) : session_(session), config_(std::move(config)), host_(session.is_host()) {
    bool required = false;
    for (const Capability& c : session_.endpoint().config().hello.capabilities)
        required = required || (c.id == kCapabilityProgress && c.required);
    if (!required) error_ = "the session's Hello must require engine.progress";
    if (config_.kinds.empty() || config_.kinds.size() > 0xffff) error_ = "kinds: 1 .. 65535";
}

bool Progress::merge(const ProgressEvent& ev, bool& refused) {
    refused = false;
    if (ev.kind >= config_.kinds.size()) {
        refused = true;
        return false;
    }
    auto it = state_.find(key(ev.kind, ev.id));
    if (it == state_.end()) {
        const uint64_t first = merged_value(config_.kinds[ev.kind], config_.kinds[ev.kind] == Merge::kBits ? kAllBits : 0, ev.value);
        if (first == 0 || first == kAllBits) return false;  // (0, and kBits' no bits set, is every rule's nothing: never stored)
        if (state_.size() >= config_.max_entries) {
            refused = true;
            return false;
        }
        state_.emplace(key(ev.kind, ev.id), first);
        return true;
    }
    const uint64_t merged = merged_value(config_.kinds[ev.kind], it->second, ev.value);
    if (merged == it->second) return false;
    it->second = merged;
    return true;
}

uint64_t Progress::merged_value(Merge rule, uint64_t now, uint64_t value) {
    switch (rule) {
    case Merge::kOr: return now | value;
    case Merge::kMax: return std::max(now, value);
    case Merge::kLast: return value;
    case Merge::kBits: {
        const uint64_t mask = value >> 32;
        return kAllBits | (((now & ~mask) | (value & mask)) & 0xffffffffu);
    }
    }
    return now;
}

bool Progress::record(uint16_t kind, uint32_t id, uint64_t value) {
    if (!valid()) return false;
    bool refused;
    if (!merge({kind, id, value}, refused)) {
        stats_.refused += refused;
        return false;
    }
    ++stats_.recorded;
    const ProgressEvent ev{kind, id, state_[key(kind, id)]};
    if (host_) {
        append(ev);
        send_events(kAllMembers, kEvents, {ev});
    } else {
        // (the write itself for kBits: the host merges only the bits it names; the merged value for the others)
        to_report_.push_back(config_.kinds[kind] == Merge::kBits ? ProgressEvent{kind, id, value} : ev);
    }
    return true;
}

uint64_t Progress::value(uint16_t kind, uint32_t id) const {
    auto it = state_.find(key(kind, id));
    if (it != state_.end()) return it->second;
    return kind < config_.kinds.size() && config_.kinds[kind] == Merge::kBits ? kAllBits : 0;
}

std::vector<ProgressEvent> Progress::state_events() const {
    std::vector<ProgressEvent> events;
    events.reserve(state_.size());
    for (const auto& [k, v] : state_) events.push_back({static_cast<uint16_t>(k >> 32), static_cast<uint32_t>(k), v});
    return events;
}

void Progress::append(const ProgressEvent& ev) {
    log_.push_back(ev);
    if (log_.size() <= config_.max_log || log_.size() <= 2 * state_.size()) return;
    log_ = state_events();
    ++log_rewritten_;
}

void Progress::send_events(uint8_t to, uint32_t type, const std::vector<ProgressEvent>& events) {
    for (size_t at = 0; at < events.size(); at += kPerMessage) {
        const size_t n = std::min(kPerMessage, events.size() - at);
        std::vector<uint8_t> body;
        Writer w(body);
        w.u16(static_cast<uint16_t>(n));
        for (size_t i = at; i < at + n; ++i) {
            w.varint(events[i].kind);
            w.varint(events[i].id);
            w.varint(events[i].value);
        }
        if (session_.send(to, Channel::kReliable, type, body.data(), body.size())) ++stats_.messages_sent;
    }
}

void Progress::host_events(uint8_t from, const std::vector<ProgressEvent>& events) {
    (void)from;
    std::vector<ProgressEvent> changed;
    for (const ProgressEvent& ev : events) {
        bool refused;
        if (merge(ev, refused)) {
            const ProgressEvent now{ev.kind, ev.id, state_[key(ev.kind, ev.id)]};
            append(now);
            changed.push_back(now);
            polled_.push_back(now);
            ++stats_.applied;
        }
        stats_.refused += refused;
    }
    // (to every member, the reporter too: its own merge finds nothing new, and an event two members reported at once
    // reaches each with the merged value)
    if (!changed.empty()) send_events(kAllMembers, kEvents, changed);
}

bool Progress::on_event(const SessionEvent& e) {
    if (e.kind != SessionEvent::Kind::kMessage || e.type < kReport || e.type > kSynced) return false;
    if (!valid()) return true;
    ++stats_.messages_received;
    std::vector<ProgressEvent> events;
    if (host_ && e.type == kReport) {
        if (!read_events(e, events)) {
            ++stats_.refused;
            return true;
        }
        host_events(e.member, events);
    } else if (host_ && e.type == kAsk) {
        asks_[e.member].waiting = true;  // (update() answers)
    } else if (!host_ && e.member == kHostMember && e.type == kEvents) {
        if (!read_events(e, events)) {
            ++stats_.refused;
            return true;
        }
        for (const ProgressEvent& ev : events) {
            bool refused;
            if (merge(ev, refused)) {
                polled_.push_back({ev.kind, ev.id, state_[key(ev.kind, ev.id)]});
                ++stats_.applied;
            }
            stats_.refused += refused;
        }
    } else if (!host_ && e.member == kHostMember && e.type == kSynced) {
        Reader r(e.data.data(), e.data.size());
        const uint32_t n = r.u32();
        if (!r.ok()) {
            ++stats_.refused;
            return true;
        }
        log_seen_ = n;
        synced_ = true;
    }
    return true;
}

void Progress::update(uint64_t now_us) {
    if (!valid()) return;
    for (auto& [member, ask] : asks_) {
        if (!ask.waiting || (ask.answered && now_us - ask.at < kAnswerEveryUs)) continue;
        ask = {false, true, now_us};
        // the merged state, as events, then the log's length
        send_events(member, kEvents, state_events());
        std::vector<uint8_t> body;
        Writer w(body);
        w.u32(static_cast<uint32_t>(log_.size()));
        if (session_.send(member, Channel::kReliable, kSynced, body.data(), body.size())) ++stats_.messages_sent;
    }
    if (host_ || session_.member() == kNoMember || session_.ended()) return;
    if (!asked_) {
        asked_ = session_.send(kHostMember, Channel::kReliable, kAsk, nullptr, 0);
        stats_.messages_sent += asked_;
    }
    if (!to_report_.empty()) {
        send_events(kHostMember, kReport, to_report_);
        to_report_.clear();
    }
}

bool Progress::poll(ProgressEvent& out) {
    if (polled_.empty()) return false;
    out = polled_.front();
    polled_.pop_front();
    return true;
}

}  // namespace rac::net
