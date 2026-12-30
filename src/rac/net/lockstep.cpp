// rac::net's Lockstep (lockstep.h): service message types 16 .. 21 on the Session (online.md section 9.11).
#include "lockstep.h"

#include <algorithm>
#include <cstring>

namespace rac::net {

namespace {

enum : uint32_t {
    kGuestInputs = 16,  // guest -> host, unreliable: u32 the first complete tick it lacks, u32 first, u16 count, records
    kHostInputs = 17,   // host -> guest, unreliable: u32 the first of its ticks the host lacks, u32 first, u16 count, ticks
    kChecksum = 18,     // guest -> host, reliable: u32 tick, u64 hash
    kDesync = 19,       // host -> guests, reliable: u32 tick, u8 member; member kNoMember: not a mismatch but the tick the host
                        // holds at to give its state again (resync, online.md 9.29)
    kEarlyInputs = 20,  // host -> guests, unreliable: u32 first, u16 count, per tick: u64 slots known, their records
    kClock = 21,        // host -> guests, unreliable, ten a second: f64 the host's clock in ticks when sent; u8 the guest's
                        // lead (only with LockstepConfig::max_lead, online.md 9.31: a guest that does not know it reads the clock alone)
    kSlotAdded = 22,    // host -> guests, reliable (to the newcomer also repeated until its inputs come): u32 tick, u8 member,
                        // u8 count, its slots (drop-in, online.md 9.20)
    kRoom = 23,         // a room's message (LockstepConfig::room, online.md 9.21 F2): u8 room, u8 the inner type (16 .. 22),
                        // its body; between the room's members (through the session's host when it is not one of them)
};
constexpr uint64_t kClockEveryUs = 100'000;
// (the input messages: sent at once when anything in them changed, else again at most this often. A machine waiting
// in a loop calls update() thousands of times a second: 35 000 datagrams a second from a guest receiving the host's state,
// online.md 9.25)
constexpr uint64_t kResendEveryUs = 4'000;
// (a guest's lead, pace_remotes: a wait shorter than a quarter of a tick is not seen by anyone)
constexpr uint64_t kPaceWindowUs = 1'000'000, kLateUs = 4'000, kLateApartUs = 250'000, kQuietUs = 15'000'000, kQuietMostUs = 240'000'000;
constexpr uint32_t kHashesKept = 64;  // checksums kept each way
constexpr uint32_t kAhead = 4096;  // ticks accepted ahead of the first one missing (more: a broken or hostile peer)
// (going on without a guest, 9.35. The ticks after a start, a join or a resync that wait for everybody: each machine is still taking
// the state)
constexpr uint32_t kSettleTicks = 60;
constexpr uint64_t kAgainUs = 10'000'000;  // (late again within this time: it is waited for half as long, and then a quarter)
constexpr uint64_t kAwayUs = 500'000;      // (nothing new from it for this long: it is not there)
// (one that is there and has ticks to play must gain kGainTicks on the stream every kCatchUpUs. If it does not, its machine is too slow:
// it is waited for, once, unless that would stop the others for more than kMostWaited)
constexpr int32_t kGainTicks = 30, kMostWaited = 180;
constexpr uint64_t kCatchUpUs = 5'000'000;
// (one that has played all there is, its records late all the same, for kNearUs: if its round trip fits its lead it only runs a little
// behind, and a short wait puts it in step. If it does not fit, or that wait was of no use, it is kFar, after kFarUs. The wait is tried
// again after kAgainUs, then twice that, up to kTryMostUs. All there is: what the host sent a round trip ago, give or take kNearTicks,
// and it gets no closer, by kStillTicks)
constexpr int32_t kNearTicks = 6, kStillTicks = 3;
constexpr uint64_t kNearUs = 1'000'000, kFarUs = 250'000, kTryMostUs = 320'000'000;
constexpr uint32_t kInTimeTicks = 60;  // (from kFar to kInStep: so many of its records in a row in time)
// (one whose round trip does not fit, in step only because the others wait for it, kWaitsUs of every second for kWeighs seconds: kFar too.
// Not one that has ticks left to play, whose machine is slow, nor for kSlowUs after one had to be waited for because of that)
constexpr uint64_t kWeighUs = 1'000'000, kWaitsUs = 100'000, kSlowUs = 300'000'000;
constexpr uint32_t kWeighs = 3;
// (to a guest that lacks more ticks than a message holds, send_many: kMoreMessages every kMoreUs, 24 ticks a frame for 8 players; from
// the first it lacks every kFirstUs once that has not moved for kLostUs; everything again when it has not for kStuckUs)
constexpr uint32_t kMoreMessages = 3;
constexpr uint64_t kMoreUs = 15'000, kFirstUs = 30'000, kLostUs = 50'000, kStuckUs = 600'000;

}  // namespace

void Lockstep::bind_generation(uint8_t member, uint64_t value) {
    if (!config_.generations) return;
    if (value) generations_[member] = value;
    else generations_.erase(member);
}
uint64_t Lockstep::generation(uint8_t member) const {
    const auto it = generations_.find(member);
    return it == generations_.end() ? 0 : it->second;
}

bool Lockstep::send_(uint8_t to, Channel channel, uint32_t type, const void* data, size_t size) {
    if (!config_.generations && config_.room == 0) return session_.send(to, channel, type, data, size);
    std::vector<uint8_t> body;
    Writer w(body);
    w.u8(config_.room);
    w.u8(static_cast<uint8_t>(type));
    if (config_.generations) {
        const auto id = generation(to);
        if (!id) return false;
        w.u64(id);
    }
    w.bytes(data, size);
    return session_.send(to, channel, kRoom, body.data(), body.size());
}

bool Lockstep::send_all(Channel channel, uint32_t type, const void* data, size_t size) {
    if (!config_.generations && config_.room == 0) return session_.send(kAllMembers, channel, type, data, size);
    bool any = false;  // (a room's host: to each member of the room, not the session's others)
    for (const Remote& rm : remotes_)
        if (!rm.gone && rm.member != kNoMember) any = send_(rm.member, channel, type, data, size) || any;
    return any;
}

Lockstep::Lockstep(Session& session, LockstepConfig config)
    : session_(session), config_(config),
      host_(config.room == 0 ? session.is_host() : session.member() == config.room_host) {
    const Roster& r = session_.roster();
    if (r.phase != Roster::Phase::kRunning) error_ = "the session has not started";
    if (config_.input_size == 0 || config_.input_size > 255) error_ = "input_size is 1 .. 255";
    bool required = false;
    for (const Capability& c : session_.endpoint().config().hello.capabilities)
        required = required || (c.id == kCapabilityLockstep && c.required);
    if (!required) error_ = "the session's Hello must require engine.lockstep";
    for (const SessionPlayer& p : r.players) slots_ = std::max<size_t>(slots_, p.slot + 1u);
    slots_ = std::max(slots_, config_.capacity);
    if (slots_ > kMaxPlayers) error_ = "more than 64 slots";  // (a tick's slots are the bits of a u64)
    if (session_.joined_running() && config_.capacity == 0) error_ = "drop-in needs LockstepConfig::capacity";
    if (slots_ * config_.input_size + 16 + (config_.generations ? 10 : 0) > kMaxMessageSize) error_ = "a tick's inputs do not fit one message";
    for (const SessionPlayer* p : r.of_member(session_.member())) local_slots_.push_back(p->slot);
    if (local_slots_.empty() && !host_) error_ = "this machine has no player in the table";
    if (config_.lead < config_.delay) config_.lead = config_.delay;
    lead_ = config_.lead;
    if (!error_.empty()) return;
    if (config_.room != 0) {
        if (config_.capacity == 0) error_ = "a room needs LockstepConfig::capacity";
        if (session_.member() == kNoMember) error_ = "a room needs this machine's member number";
        if (!host_ && !config_.room_join &&
            std::find(config_.room_members.begin(), config_.room_members.end(), session_.member()) == config_.room_members.end())
            error_ = "this machine is not among the room's members";
        if (!error_.empty()) return;
    }
    const bool joining = config_.room != 0 ? config_.room_join : session_.joined_running();
    if (!host_ && joining) {  // (drop-in: nothing until the host's slot event names this machine's tick)
        awaiting_ = true;
        return;
    }
    // ticks below the delay: zero inputs, the same everywhere
    for (uint32_t t = 0; t < config_.delay; ++t) complete_[t].assign(slots_ * config_.input_size, 0);
    complete_upto_ = input_tick_ = host_acked_ = config_.delay;
    if (host_) {
        std::vector<uint8_t> members;
        if (config_.room != 0) {  // (a room: its members only, the room's host not among its remotes)
            for (uint8_t m : config_.room_members)
                if (m != session_.member() && std::find(members.begin(), members.end(), m) == members.end()) members.push_back(m);
        } else {
            for (const SessionPlayer& p : r.players)
                if (p.member != kHostMember && std::find(members.begin(), members.end(), p.member) == members.end())
                    members.push_back(p.member);
        }
        for (uint8_t m : members) {
            Remote rm;
            rm.member = m;
            for (const SessionPlayer* p : r.of_member(m)) rm.slots.push_back(p->slot);
            rm.next_needed = rm.acked = config_.delay;
            remotes_.push_back(std::move(rm));
        }
        slot_remote_.assign(slots_, -1);
        for (size_t i = 0; i < remotes_.size(); ++i)
            for (uint8_t sl : remotes_[i].slots) {
                slot_remote_[sl] = static_cast<int>(i);
                if (goes_on()) config_.late->reset(sl);
            }
        all_before_ = config_.delay + kSettleTicks;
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

// `needed`: the host's simulation wants tick_ now, and go_on_without() decided for each guest that lacks it
void Lockstep::host_complete(bool needed) {
    const size_t n = config_.input_size;
    for (;;) {
        const uint32_t t = complete_upto_;
        if (t >= hold_from_) return;  // (drop-in: held at the join's tick until release())
        auto own = own_.find(t);
        if (own == own_.end() && !local_slots_.empty()) return;  // (a dedicated host has no records of its own)
        bool someone = !local_slots_.empty();
        for (const Remote& rm : remotes_) {
            if ((rm.gone && t >= rm.gone_from) || t < rm.from) continue;
            if (rm.inputs.find(t) == rm.inputs.end() &&
                !(needed && t == tick_ && (rm.pace == Remote::Pace::kWithout || rm.pace == Remote::Pace::kFar)))
                return;
            someone = true;
        }
        if (!someone) return;  // (a dedicated host whose guests are all gone)
        std::vector<uint8_t> all(slots_ * n, 0);
        for (size_t i = 0; i < local_slots_.size(); ++i)
            std::memcpy(all.data() + local_slots_[i] * n, own->second.data() + i * n, n);
        if (remotes_.empty() && local_slots_.empty()) return;  // (a dedicated host alone: nothing to complete)
        for (Remote& rm : remotes_) {
            if ((rm.gone && t >= rm.gone_from) || t < rm.from) continue;  // (zeros from the tick the host chose; before a join)
            const auto in = rm.inputs.find(t);
            if (in == rm.inputs.end()) {  // (late: go_on_without)
                for (uint8_t sl : rm.slots) config_.late->stand_in(sl, all.data() + sl * n);
                rm.next_needed = t + 1;
                while (rm.inputs.count(rm.next_needed)) ++rm.next_needed;
                rm.in_time = 0;
                ++stats_.stood_in;
                continue;
            }
            for (size_t i = 0; i < rm.slots.size(); ++i) {
                std::memcpy(all.data() + rm.slots[i] * n, in->second.data() + i * n, n);
                if (goes_on()) config_.late->in_time(rm.slots[i], all.data() + rm.slots[i] * n);
            }
            if (rm.pace == Remote::Pace::kFar) {
                if (waits_from_ == 0) ++rm.in_time;  // (not while the host waits for somebody: any record is in time then)
                if (rm.in_time < kInTimeTicks) continue;
            }
            if (rm.pace != Remote::Pace::kInStep) rm.heavy = 0;
            rm.pace = Remote::Pace::kInStep;
        }
        complete_[t] = std::move(all);
        ++complete_upto_;
    }
}

void Lockstep::may_go_on_without(uint8_t member, bool yes) {
    may_go_on_.erase(std::remove(may_go_on_.begin(), may_go_on_.end(), member), may_go_on_.end());
    if (yes) may_go_on_.push_back(member);
}

bool Lockstep::gone_on_without(uint8_t member) const {
    for (const Remote& rm : remotes_)
        if (rm.member == member && !rm.gone) return rm.pace == Remote::Pace::kWithout;
    return false;
}

bool Lockstep::poll_left_behind(uint8_t& member) {
    if (left_behind_.empty()) return false;
    member = left_behind_.front();
    left_behind_.pop_front();
    return true;
}

// the host, when its simulation wants a tick that is not complete (online.md 9.35): completed here if each guest it lacks may be, and
// has been waited for long enough. Never ahead of the simulation: until then a record can still come in time
void Lockstep::go_on_without() {
    if (complete_upto_ != tick_ || tick_ >= hold_from_) return;
    if (!local_slots_.empty() && own_.find(tick_) == own_.end()) return;  // (this machine's own record first)
    if (waits_from_ == 0) waits_from_ = now_ ? now_ : 1;
    if (tick_ < all_before_) return;
    const auto lacks = [&](const Remote& rm) {
        return !(rm.gone && tick_ >= rm.gone_from) && tick_ >= rm.from && !rm.inputs.count(tick_);
    };
    bool wait = false;
    for (Remote& rm : remotes_) {
        if (!lacks(rm)) continue;
        if (!rm.heard || !named(rm.member)) {  // (one that never sent a record is still starting)
            wait = true;
            continue;
        }
        if (rm.lacks_from == 0) rm.lacks_from = now_ ? now_ : 1;
        wait = waits_for(rm) || wait;
    }
    if (wait) return;
    for (Remote& rm : remotes_) {
        if (!lacks(rm) || rm.pace == Remote::Pace::kWithout) continue;
        if (rm.pace != Remote::Pace::kFar) {
            gone_without(rm);
        } else if (now_ - rm.late_at >= kLateApartUs) {  // (for its lead, pace_remotes: with a longer one it may be in time)
            ++rm.late;
            rm.late_at = now_;
        }
    }
    host_complete(true);
}

uint64_t Lockstep::trip_us(const Remote& rm) const {
    const uint64_t rtt = session_.rtt_us(rm.member);
    return rtt != 0 ? rtt : rm.trip;
}

// can this guest's records come in time? They take a round trip, and a tick for the frames of the two machines
bool Lockstep::in_reach(const Remote& rm) const {
    return trip_us(rm) + config_.tick_us <= uint64_t{std::max(lead_of(rm), config_.max_lead)} * config_.tick_us;
}

// does the host wait for this guest's record of tick_? What it is (Pace) is decided here too, from the last of its records that came
bool Lockstep::waits_for(Remote& rm) {
    using Pace = Remote::Pace;
    const uint64_t now = now_ ? now_ : 1;
    const bool away = now - rm.heard_at >= kAwayUs;
    const int32_t late = static_cast<int32_t>(tick_ - rm.newest);
    const uint32_t few = lead_of(rm) + 2;  // (what it may have in hand and be level: a guest in step has as many, 9.31)
    if (rm.pace == Pace::kInStep) {
        const uint32_t again = rm.gone_at != 0 && now - rm.gone_at < kAgainUs ? std::min(rm.gone_before + 1, 2u) : 0;
        return now - waits_from_ < config_.wait_us >> again;
    }
    if (rm.pace == Pace::kWaitedFor) {
        if (away) {  // (silent, not slow: over, also when the host has to wait for another one meanwhile)
            gone_without(rm);
            return false;
        }
        if (now - rm.waited_from >= rm.waited_most) {  // (not even half as fast as the game)
            leave_behind(rm);
            return false;
        }
        return true;
    }
    if (rm.pace == Pace::kFar && (away || rm.backlog > few + kNearTicks)) gone_without(rm);  // (not only far)
    if (away) {
        rm.back_at = rm.level_at = 0;
        return false;
    }
    const int32_t trip = static_cast<int32_t>((trip_us(rm) + config_.tick_us - 1) / config_.tick_us);
    if (rm.backlog <= few && late <= std::max(trip - static_cast<int32_t>(lead_of(rm)), 0) + kNearTicks) {
        rm.back_at = 0;
        if (rm.level_at == 0 || late + kStillTicks < rm.level_late) {
            rm.level_at = now;
            rm.level_late = late;
        }
        if (in_reach(rm) && (rm.tried_at == 0 || now - rm.tried_at >= rm.try_every)) {
            if (now - rm.level_at < kNearUs) return false;
            rm.tried_at = now;
            rm.try_every = std::min(std::max(rm.try_every * 2, kAgainUs), kTryMostUs);
            wait_once(rm, late);
            return true;
        }
        if (rm.pace == Pace::kWithout && now - rm.level_at >= kFarUs) {
            rm.pace = Pace::kFar;
            rm.in_time = 0;
        }
        return false;
    }
    rm.level_at = 0;
    if (rm.pace == Pace::kFar) return false;
    if (rm.back_at == 0 || late + kGainTicks <= rm.back_late) {
        rm.back_at = now;
        rm.back_late = late;
    }
    if (now - rm.back_at < kCatchUpUs) return false;
    if (late > kMostWaited) {
        leave_behind(rm);
        return false;
    }
    rm.slow_at = now;
    wait_once(rm, late);
    return true;
}

// the stream goes on without it from tick_
void Lockstep::gone_without(Remote& rm) {
    rm.pace = Remote::Pace::kWithout;
    rm.back_at = rm.level_at = 0;
    rm.gone_before = rm.gone_at != 0 && now_ - rm.gone_at < kAgainUs ? rm.gone_before + 1 : 0;
    if (rm.gone_before == 0) rm.tried_at = rm.try_every = 0;  // (it was in step for long)
    rm.gone_at = now_ ? now_ : 1;
    ++stats_.gone_on;
    ++rm.late;  // (for its lead, pace_remotes: a late moment, and no more of them until it is back)
    rm.late_at = now_;
    rm.late_since = 0;
}

void Lockstep::wait_once(Remote& rm, int32_t late) {
    rm.pace = Remote::Pace::kWaitedFor;
    rm.back_at = rm.level_at = 0;
    rm.waited_from = now_ ? now_ : 1;
    rm.waited_most = static_cast<uint64_t>(std::max(late, 0) * 2 + 60) * config_.tick_us;
}

// the host, after each tick: what each guest made it wait. One it waits for all the time though that one plays each tick as it gets it is
// too far away to be in step, and none of these waits is long enough to go on without it: the others would play slower as long as it is there
void Lockstep::weigh_waits() {
    for (Remote& rm : remotes_) {
        if (rm.lacks_from != 0) rm.waited += now_ - std::min(now_, rm.lacks_from);
        rm.lacks_from = 0;
        if (now_ - rm.weighed_at < kWeighUs) continue;
        const bool slow = rm.backlogs * 2 >= rm.backlogs_n * 3 || (rm.slow_at != 0 && now_ - rm.slow_at < kSlowUs);
        const bool far = rm.pace == Remote::Pace::kInStep && !in_reach(rm) && rm.waited >= kWaitsUs && !slow;
        rm.heavy = far ? rm.heavy + 1 : 0;
        if (rm.heavy >= kWeighs) {
            rm.pace = Remote::Pace::kFar;
            rm.heavy = rm.in_time = 0;
            rm.level_at = 0;
            rm.tried_at = now_ ? now_ : 1;  // (waiting is what it did until now)
            rm.try_every = std::min(std::max(rm.try_every * 2, kAgainUs), kTryMostUs);
        }
        rm.weighed_at = now_;
        rm.waited = 0;
        rm.backlogs = rm.backlogs_n = 0;
    }
}

// it leaves the stream as a member that left the session: zeros from its first missing tick
void Lockstep::leave_behind(Remote& rm) {
    rm.gone = true;
    rm.gone_from = rm.next_needed;
    ++stats_.left_behind;
    if (config_.room == 0) {
        session_.kick(rm.member, false, Reason::kLeftBehind);  // (its kMemberLeft comes at the next update)
        return;
    }
    left_behind_.push_back(rm.member);
    bind_generation(rm.member, 0);
}

void Lockstep::drop_left_behind() {
    if (tick_ < all_before_) return;
    bool left = false;
    for (Remote& rm : remotes_) {
        if (rm.gone || !rm.heard || !named(rm.member)) continue;
        const int32_t late = rm.pace == Remote::Pace::kInStep ? 0 : static_cast<int32_t>(tick_ - rm.newest);
        if (late <= static_cast<int32_t>(config_.most_behind) && complete_upto_ - rm.acked <= config_.most_behind) continue;
        leave_behind(rm);
        left = true;
    }
    if (left) host_complete();
}

const uint8_t* Lockstep::early(uint32_t tick, size_t slot) const {
    const size_t n = config_.input_size;
    if (slot >= slots_ || tick < complete_upto_) return nullptr;
    if (!host_) {
        auto it = early_.find(tick);
        if (it == early_.end() || !(it->second.mask >> slot & 1)) return nullptr;
        return it->second.records.data() + slot * n;
    }
    const int r = slot < slot_remote_.size() ? slot_remote_[slot] : -1;
    if (r < 0) {
        auto own = own_.find(tick);
        if (own == own_.end()) return nullptr;
        for (size_t i = 0; i < local_slots_.size(); ++i)
            if (local_slots_[i] == slot) return own->second.data() + i * n;
        return nullptr;
    }
    const Remote& rm = remotes_[static_cast<size_t>(r)];
    auto in = rm.inputs.find(tick);
    if (in == rm.inputs.end()) return nullptr;
    for (size_t i = 0; i < rm.slots.size(); ++i)
        if (rm.slots[i] == slot) return in->second.data() + i * n;
    return nullptr;
}

void Lockstep::send_early() {
    // every record known for the ticks not yet complete, the same message to every guest
    const size_t n = config_.input_size;
    uint32_t last = complete_upto_;
    if (!own_.empty()) last = std::max(last, own_.rbegin()->first + 1);
    for (const Remote& rm : remotes_)
        if (!rm.gone && !rm.inputs.empty()) last = std::max(last, rm.inputs.rbegin()->first + 1);
    if (last <= complete_upto_) return;
    std::vector<uint8_t> body, rec(slots_ * n);
    Writer w(body);
    w.u32(complete_upto_);
    const size_t count_at = body.size();
    w.u16(0);
    uint16_t count = 0;
    for (uint32_t t = complete_upto_; t < last; ++t) {
        uint64_t mask = 0;
        size_t size = 0;
        for (size_t s = 0; s < slots_; ++s)
            if (const uint8_t* r = early(t, s)) {
                mask |= uint64_t{1} << s;
                std::memcpy(rec.data() + size, r, n);
                size += n;
            }
        if (body.size() + 8 + size + (config_.generations ? 10 : 0) > kMaxMessageSize) break;
        w.u64(mask);
        w.bytes(rec.data(), size);
        ++count;
    }
    body[count_at] = static_cast<uint8_t>(count);
    body[count_at + 1] = static_cast<uint8_t>(count >> 8);
    for (const Remote& rm : remotes_)
        if (!rm.gone && send_(rm.member, Channel::kUnreliable, kEarlyInputs, body.data(), body.size()))
            ++stats_.messages_sent;
}

bool Lockstep::advance(std::vector<uint8_t>& inputs) {
    if (!valid() || awaiting_) return false;
    if (goes_on()) {
        drop_left_behind();
        go_on_without();
    }
    // (this frame's inputs leave now: left to the next update they left a frame later, and two with the message's own queue)
    if (config_.send_at_once && started_ && !session_.ended()) {
        send_inputs();
        session_.endpoint().send_now(now_);
    }
    auto it = complete_.find(tick_);
    if (it == complete_.end()) {
        ++stats_.stalls;
        pace_remotes(true);
        return false;
    }
    inputs = it->second;
    ++tick_;
    if (tick_ >= complete_upto_ && tick_ >= host_at_) catching_up_ = false;
    waits_from_ = 0;
    if (goes_on()) weigh_waits();
    pace_remotes(false);
    trim();
    return true;
}

// the host, at each advance(): how early each guest's inputs come, and the lead that follows it (sent with the clock)
void Lockstep::pace_remotes(bool waiting) {
    if (!host_ || config_.max_lead <= config_.lead) return;
    for (Remote& rm : remotes_) {
        if (rm.gone) continue;
        if (rm.lead == 0) {
            rm.lead = config_.lead;
            rm.window_from = rm.quiet_from = now_;
            rm.quiet_for = kQuietUs;
        }
        // (held for a join or a resync, or its first inputs not here yet: not the network's doing)
        if (hold_from_ != kNoHold || rm.next_needed <= rm.from + config_.max_lead) {
            rm.late_since = 0;
            rm.window_from = rm.quiet_from = now_;
            rm.late = 0;
            continue;
        }
        if (waiting) {
            const bool counted = rm.pace == Remote::Pace::kWithout || rm.pace == Remote::Pace::kFar;  // (go_on_without)
            if (rm.next_needed <= tick_ && rm.late_since == 0 && !counted) rm.late_since = now_ ? now_ : 1;
            continue;
        }
        if (rm.late_since != 0) {
            if (now_ - rm.late_since >= kLateUs && now_ - rm.late_at >= kLateApartUs) {  // (waits close together: one late moment)
                ++rm.late;
                rm.late_at = now_;
            }
            rm.late_since = 0;
        }
        if (now_ - rm.window_from < kPaceWindowUs) continue;
        rm.window_from = now_;
        rm.late_windows = (rm.late_windows << 1 | (rm.late != 0 ? 1u : 0u)) & 0x1fu;
        const bool again = rm.late >= 2 || (rm.late_windows & (rm.late_windows - 1)) != 0;  // (one wait alone is let pass)
        if (rm.late != 0) {
            if (again && rm.lead < config_.max_lead) {
                ++rm.lead;
                if (rm.lowered_at != 0 && now_ - rm.lowered_at < kQuietUs) rm.quiet_for = std::min(rm.quiet_for * 2, kQuietMostUs);
                rm.lowered_at = 0;
                rm.late_windows = 0;
            }
            rm.quiet_from = now_;
        } else if (now_ - rm.quiet_from >= rm.quiet_for) {
            // (tried, not computed: a guest that fell behind while it waited stays behind with its inputs just in time; the
            // host then waits once, the guest is in step again, and nothing is late after it)
            if (rm.lowered_at != 0) rm.quiet_for = kQuietUs;  // (the last lowering held)
            rm.lowered_at = 0;
            if (rm.lead > config_.lead) {
                --rm.lead;
                rm.lowered_at = now_;
            }
            rm.quiet_from = now_;
        }
        rm.late = 0;
    }
}

void Lockstep::report_checksum(uint32_t tick, uint64_t hash) {
    if (!valid() || !checksum_due(tick)) return;
    if (!host_) {
        std::vector<uint8_t> body;
        Writer w(body);
        w.u32(tick);
        w.u64(hash);
        send_(host_member(), Channel::kReliable, kChecksum, body.data(), body.size());
        return;
    }
    if (tick < resync_tick_) return;  // (before the state the host is about to give: known to differ)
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
            send_all(Channel::kReliable, kDesync, body.data(), body.size());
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

bool Lockstep::resync() {
    if (!host_ || !valid() || local_slots_.empty() || hold_from_ != kNoHold) return false;
    const uint32_t t = complete_upto_;
    hold_from_ = t;
    resync_from(t);
    std::vector<uint8_t> body;
    Writer w(body);
    w.u32(t);
    w.u8(kNoMember);
    send_all(Channel::kReliable, kDesync, body.data(), body.size());
    return true;
}

void Lockstep::resync_from(uint32_t tick) {
    resync_tick_ = tick;
    resyncs_.push_back(tick);
    host_hashes_.clear();  // (every one is of a tick before it)
    guest_hashes_.clear();
    desyncs_.clear();
}

std::vector<uint8_t> Lockstep::resync_members() const {
    std::vector<uint8_t> out;
    for (const Remote& rm : remotes_)
        if (!rm.gone && rm.member != kNoMember && rm.from < resync_tick_) out.push_back(rm.member);
    return out;
}

bool Lockstep::poll_resync(uint32_t& tick) {
    if (resyncs_.empty()) return false;
    tick = resyncs_.front();
    resyncs_.pop_front();
    return true;
}

bool Lockstep::poll_slot_event(SlotEvent& out) {
    if (slot_events_.empty()) return false;
    out = std::move(slot_events_.front());
    slot_events_.pop_front();
    return true;
}

std::vector<uint8_t> Lockstep::slot_added_body(uint32_t tick, uint8_t member, const std::vector<uint8_t>& slots) const {
    std::vector<uint8_t> body;
    Writer w(body);
    w.u32(tick);
    w.u8(member);
    w.u8(static_cast<uint8_t>(slots.size()));
    for (uint8_t s : slots) w.u8(s);
    return body;
}

// the host: a member joined the running game. Its slots join the stream at T, the first tick not complete yet (nothing
// already completed changes); with hold_on_join nothing from T is completed until release()
void Lockstep::member_joined(uint8_t member) {
    std::vector<uint8_t> slots;
    for (const SessionPlayer* p : session_.roster().of_member(member)) slots.push_back(p->slot);
    for (uint8_t s : slots)
        if (s >= slots_) {
            error_ = "a member joined beyond the capacity";  // (the session's max_players must not pass the capacity)
            return;
        }
    const uint32_t t = complete_upto_;
    for (Remote& old : remotes_) {
        if (old.member == member) old.member = kNoMember;  // (a gone member's number given again: the old one is past)
        for (uint8_t s : slots)
            if (std::find(old.slots.begin(), old.slots.end(), s) != old.slots.end() && old.gone)
                old.gone_from = std::min(old.gone_from, t);  // (its slot reused: zeros from the newcomer's tick at the latest)
    }
    Remote rm;
    rm.member = member;
    rm.slots = slots;
    rm.from = t;
    rm.next_needed = rm.acked = t;
    remotes_.push_back(std::move(rm));
    if (goes_on())
        for (uint8_t s : slots) config_.late->reset(s);
    slot_remote_.assign(slots_, -1);
    for (size_t i = 0; i < remotes_.size(); ++i)
        if (!remotes_[i].gone)
            for (uint8_t sl : remotes_[i].slots) slot_remote_[sl] = static_cast<int>(i);
    if (config_.hold_on_join) hold_from_ = hold_from_ == kNoHold ? t : std::min(hold_from_, t);
    const std::vector<uint8_t> body = slot_added_body(t, member, slots);
    send_all(Channel::kReliable, kSlotAdded, body.data(), body.size());
    joiners_.push_back({member, t, slots, now_});
    slot_seen_.push_back({t, member});
    slot_events_.push_back({t, member, slots});
}

bool Lockstep::admit(uint8_t member) {
    if (config_.generations && (!generation(member) || !config_.capacity)) return false;
    if (!host_ || !valid() || (!config_.generations && config_.room == 0) || member == session_.member() || session_.roster().of_member(member).empty())
        return false;
    for (const Remote& rm : remotes_)
        if (rm.member == member && !rm.gone) return false;  // (already in)
    member_joined(member);
    return valid();
}

bool Lockstep::dismiss(uint8_t member) {
    if (!host_ || !valid() || (config_.room == 0 && !config_.generations)) return false;
    bool any = false;
    for (Remote& rm : remotes_)
        if (rm.member == member && !rm.gone) {
            rm.gone = true;
            rm.gone_from = rm.next_needed;  // (as a member that left the session: zeros from its first missing tick)
            any = true;
        }
    if (any) {
        bind_generation(member, 0);
        host_complete();
    }
    return any;
}

void Lockstep::release() {
    if (!host_ || hold_from_ == kNoHold) return;
    wait_for_all(hold_from_ + kSettleTicks);
    hold_from_ = kNoHold;
    host_complete();
}

bool Lockstep::poll(SessionEvent& out) {
    if (events_.empty()) return false;
    out = std::move(events_.front());
    events_.pop_front();
    return true;
}

double Lockstep::clock_ticks(uint64_t now) const {
    if (!started_) return 0;
    return static_cast<double>(now - start_us_) / static_cast<double>(config_.tick_us) + (host_ ? 0.0 : clock_offset_);
}

void Lockstep::update(uint64_t now) {
    if (!started_) {
        started_ = true;
        start_us_ = now;
    }
    now_ = now;
    session_.update(now);
    SessionEvent e;
    while (session_.poll(e)) {
        if (e.kind == SessionEvent::Kind::kMessage && e.type >= kFirstServiceMessageType &&
            e.type <= kLastLockstepMessageType) {  // (24 .. 27, Progress's, go on to the game: progress.h)
            if (!valid()) continue;
            if (config_.generations) {
                if (e.type != kRoom || e.data.size() < 10 || e.data[0] != config_.room) continue;
                Reader header(e.data.data() + 2, 8);
                const auto id = header.u64();
                if (!id || id != generation(e.member)) continue;
                e.type = e.data[1];
                e.data.erase(e.data.begin(), e.data.begin() + 10);
                if (e.type >= kFirstServiceMessageType && e.type < kRoom) on_message(e);
            } else if (config_.room == 0) {
                if (e.type != kRoom) on_message(e);  // (another machine's room: not this stream)
            } else if (e.type == kRoom && e.data.size() >= 2 && e.data[0] == config_.room) {
                SessionEvent inner = e;  // (the room's own: unwrapped; any other room's, or the session's stream, dropped)
                inner.type = e.data[1];
                inner.data.assign(e.data.begin() + 2, e.data.end());
                if (inner.type >= kFirstServiceMessageType && inner.type < kRoom) on_message(inner);
            }
            continue;
        }
        if (e.kind == SessionEvent::Kind::kMemberJoined && host_ && valid() && config_.room == 0 && !config_.generations) member_joined(e.member);
        if (e.kind == SessionEvent::Kind::kMemberLeft) bind_generation(e.member, 0);
        if (e.kind == SessionEvent::Kind::kMemberLeft) may_go_on_without(e.member, false);  // (the number may be given again)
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
    if (valid() && !session_.ended()) {
        send_inputs();
        if (config_.send_at_once && local_slots_.empty()) session_.endpoint().send_now(now_);  // (a dedicated host: no advance() follows)
    }
    // (the host: a newcomer's slot event again every 100 ms until its first inputs come; its game may have read the session's
    // events past the start before its Lockstep was made)
    if (host_ && valid())
        for (size_t i = 0; i < joiners_.size();) {
            Joiner& j = joiners_[i];
            auto rm = std::find_if(remotes_.begin(), remotes_.end(), [&](const Remote& x) { return x.member == j.member && x.from == j.tick; });
            if (rm == remotes_.end() || rm->gone || rm->next_needed > j.tick) {
                joiners_.erase(joiners_.begin() + static_cast<long>(i));
                continue;
            }
            if (now_ - j.last_sent >= kClockEveryUs) {
                j.last_sent = now_;
                const std::vector<uint8_t> body = slot_added_body(j.tick, j.member, j.slots);
                send_(j.member, Channel::kReliable, kSlotAdded, body.data(), body.size());
            }
            ++i;
        }
}

void Lockstep::on_message(const SessionEvent& e) {
    ++stats_.messages_received;
    Reader r(e.data.data(), e.data.size());
    const size_t n = config_.input_size;
    if (awaiting_ && e.type != kSlotAdded && e.type != kClock) return;  // (drop-in: nothing of the stream before its tick)
    if (host_ && e.type == kGuestInputs) {
        auto rm = std::find_if(remotes_.begin(), remotes_.end(), [&](const Remote& x) { return x.member == e.member; });
        if (rm == remotes_.end() || rm->gone) return;
        const uint32_t acked = r.u32();  // (a dedicated host compares hashes among guests: report_checksum below)
        const uint32_t first = r.u32();
        const uint16_t count = r.u16();
        const size_t each = rm->slots.size() * n;
        if (!r.ok() || r.left() != count * each) return;
        if (const uint32_t have = std::min(acked, complete_upto_); have > rm->acked) {
            rm->acked = have;
            rm->acked_at = now_;
        }
        if (now_ - rm->message_at >= config_.wait_us) {  // (it was away: what was sent meanwhile is lost)
            rm->sent_upto = rm->acked;
            rm->trip_from = 0;
        }
        rm->message_at = now_;
        if (rm->trip_from != 0 && acked >= rm->trip_tick) {
            const uint64_t took = now_ - rm->trip_from;
            const uint64_t trip = took > config_.tick_us ? took - config_.tick_us : 1;  // (the two machines' frames)
            rm->trip = rm->trip != 0 ? (rm->trip * 7 + trip) / 8 : trip;
            rm->trip_from = 0;
        }
        if (goes_on() && count != 0 && (!rm->heard || first + count - 1 > rm->newest)) {
            // (its simulation is `lead` ticks before the newest record it gives)
            const int64_t had = int64_t{acked} - (int64_t{first} + count - 1 - lead_of(*rm));
            rm->backlog = static_cast<uint32_t>(std::clamp<int64_t>(had, 0, kAhead));
            rm->backlogs += rm->backlog;
            ++rm->backlogs_n;
        }
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t t = first + i;
            const uint8_t* rec = r.take(each);
            if (goes_on() && t >= rm->from && t <= rm->next_needed + kAhead && (!rm->heard || t > rm->newest)) {
                rm->heard = true;
                rm->newest = t;
                rm->heard_at = now_;
                if (t < rm->next_needed)  // (its tick was completed without it)
                    for (size_t s = 0; s < rm->slots.size(); ++s) config_.late->too_late(rm->slots[s], rec + s * n);
            }
            if (t < rm->next_needed || t > rm->next_needed + kAhead || rm->inputs.count(t)) continue;
            rm->inputs[t].assign(rec, rec + each);
        }
        while (rm->inputs.count(rm->next_needed)) ++rm->next_needed;
        host_complete();
    } else if (!host_ && e.type == kHostInputs && e.member == host_member()) {
        const uint32_t acked = r.u32();
        const uint32_t first = r.u32();
        const uint16_t count = r.u16();
        const size_t each = slots_ * n;
        if (!r.ok() || r.left() != count * each) return;
        host_acked_ = std::max(host_acked_, std::min(acked, input_tick_));
        if (acked > input_tick_) {  // (the host has completed a tick this machine has given nothing for)
            catching_up_ = true;
            host_at_ = std::max(host_at_, acked);
        }
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t t = first + i;
            const uint8_t* rec = r.take(each);
            if (t < complete_upto_ || t > complete_upto_ + kAhead || complete_.count(t)) continue;
            complete_[t].assign(rec, rec + each);
        }
        while (complete_.count(complete_upto_)) ++complete_upto_;
    } else if (!host_ && e.type == kEarlyInputs && e.member == host_member()) {
        uint32_t t = r.u32();
        const uint16_t count = r.u16();
        for (uint16_t i = 0; i < count && r.ok(); ++i, ++t) {
            const uint64_t mask = r.u64();
            if (!r.ok() || (slots_ < 64 && (mask >> slots_) != 0)) return;
            Early fresh;
            Early& x = t >= complete_upto_ && t <= complete_upto_ + kAhead ? early_[t] : fresh;
            if (x.records.empty()) x.records.assign(slots_ * n, 0);
            for (size_t s = 0; s < slots_; ++s) {
                if (!(mask >> s & 1)) continue;
                const uint8_t* rec = r.take(n);
                if (!rec) return;
                std::memcpy(x.records.data() + s * n, rec, n);
                x.mask |= uint64_t{1} << s;
            }
        }
    } else if (!host_ && e.type == kClock && e.member == host_member()) {
        double host_clock = 0;
        const uint64_t bits = r.u64();
        if (!r.ok()) return;
        std::memcpy(&host_clock, &bits, 8);
        if (r.left() != 0 && config_.max_lead > config_.lead) {
            const uint32_t lead = r.u8();
            if (lead >= config_.lead && lead <= config_.max_lead) lead_ = lead;
        }
        uint64_t rtt = 0;
        const std::vector<PeerId> peers = session_.endpoint().peers();
        if (peers.size() == 1)
            if (const PeerStats* st = session_.endpoint().stats(peers[0])) rtt = st->rtt_us;
        const double estimate = host_clock + static_cast<double>(rtt) / 2.0 / static_cast<double>(config_.tick_us);
        const double offset = estimate - static_cast<double>(now_ - start_us_) / static_cast<double>(config_.tick_us);
        // (the first sample as it is; then halfway to each new one: jitter moves the clock by a fraction of a tick, and a clock
        // running a few percent fast or slow is corrected within a fraction of a tick, ten times a second)
        clock_offset_ = clock_samples_++ == 0 ? offset : clock_offset_ + (offset - clock_offset_) * 0.5;
    } else if (host_ && e.type == kChecksum) {
        const uint32_t tick = r.u32();
        const uint64_t hash = r.u64();
        if (!r.ok() || !checksum_due(tick) || tick < resync_tick_) return;
        // (a guest simulates only what this host completed; and one older than the hashes kept has nothing to meet)
        Remote* from = nullptr;
        for (Remote& rm : remotes_)
            if (rm.member == e.member && !rm.gone) from = &rm;
        if (!from || tick < from->next_checksum || tick >= complete_upto_ ||
            complete_upto_ - tick > uint64_t{kHashesKept} * config_.checksum_interval) {
            ++stats_.checksums_refused;
            return;
        }
        from->next_checksum = tick + 1;
        auto own = host_hashes_.find(tick);
        if (local_slots_.empty()) {
            // a dedicated host: once every live guest has reported, the members whose hash is not the majority's (on a
            // tie, every member) are named
            auto& seen = guest_hashes_[tick];
            seen[e.member] = hash;
            for (const Remote& rm : remotes_)
                if (!rm.gone && !seen.count(rm.member)) return;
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
                    send_all(Channel::kReliable, kDesync, body.data(), body.size());
                }
            }
            guest_hashes_.erase(tick);
        } else if (own == host_hashes_.end()) {
            guest_hashes_[tick][e.member] = hash;
        } else if (own->second != hash) {
            desyncs_.push_back({tick, e.member});
            std::vector<uint8_t> body;
            Writer w(body);
            w.u32(tick);
            w.u8(e.member);
            send_all(Channel::kReliable, kDesync, body.data(), body.size());
        }
    } else if (!host_ && e.type == kSlotAdded && e.member == host_member()) {
        SlotEvent se;
        se.tick = r.u32();
        se.member = r.u8();
        const uint8_t count = r.u8();
        for (uint8_t i = 0; i < count && r.ok(); ++i) se.slots.push_back(r.u8());
        if (!r.ok()) return;
        for (uint8_t s : se.slots)
            if (s >= slots_) return;
        if (std::find(slot_seen_.begin(), slot_seen_.end(), std::make_pair(se.tick, se.member)) != slot_seen_.end()) return;
        if (awaiting_) {
            if (se.member != session_.member()) return;  // (an earlier join's, before this machine's own: not its stream)
            awaiting_ = false;
            tick_ = complete_upto_ = input_tick_ = host_acked_ = se.tick;
            complete_.clear();  // (nothing was taken while waiting: the host sends from the tick on)
            own_.clear();
            early_.clear();
        }
        slot_seen_.push_back({se.tick, se.member});
        slot_events_.push_back(std::move(se));
    } else if (!host_ && e.type == kDesync && e.member == host_member()) {
        const uint32_t tick = r.u32();
        const uint8_t member = r.u8();
        if (!r.ok()) return;
        if (member != kNoMember) desyncs_.push_back({tick, member});
        else if (tick >= tick_) resync_from(tick);
    }
}

uint64_t Lockstep::send_signature() const {
    // what the input messages would say: changed, they are sent now
    uint64_t h = 0x9e3779b97f4a7c15ull;
    auto mix = [&h](uint64_t v) { h = (h ^ v) * 0x100000001b3ull; };
    mix(complete_upto_);
    mix(input_tick_);
    mix(host_acked_);
    mix(own_.empty() ? 0 : own_.rbegin()->first + 1);
    for (const Remote& rm : remotes_) {
        mix(rm.member);
        mix(rm.gone ? 1 : 0);
        mix(rm.next_needed);
        mix(rm.acked);
        mix(rm.inputs.empty() ? 0 : rm.inputs.rbegin()->first + 1);
    }
    mix(early_.size());
    return h;
}

void Lockstep::send_inputs() {
    const size_t n = config_.input_size;
    std::vector<uint8_t> body;
    if (awaiting_) return;
    const uint64_t sig = send_signature();
    const bool due = !sent_once_ || sig != last_sent_sig_ || now_ - last_sent_us_ >= kResendEveryUs;
    if (due) {
        sent_once_ = true;
        last_sent_sig_ = sig;
        last_sent_us_ = now_;
    }
    if (!host_) {
        if (!due) return;
        // this machine's records from the first the host lacks, as many as fit
        const size_t each = local_slots_.size() * n;
        const uint32_t room = static_cast<uint32_t>((kMaxMessageSize - 10 - (config_.generations ? 10 : 0)) / each);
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
        if (send_(host_member(), Channel::kUnreliable, kGuestInputs, body.data(), body.size())) ++stats_.messages_sent;
        return;
    }
    const size_t each = slots_ * n;
    const uint32_t room = static_cast<uint32_t>((kMaxMessageSize - 10 - (config_.generations ? 10 : 0)) / each);
    for (Remote& rm : remotes_) {
        if (rm.gone || !due) continue;
        const uint32_t lacks = complete_upto_ > rm.acked ? complete_upto_ - rm.acked : 0;
        if (lacks > room && goes_on() && named(rm.member)) {
            send_many(rm, room);
            continue;
        }
        send_ticks(rm, rm.acked, std::min(lacks, room));
        rm.sent_upto = std::max(rm.sent_upto, rm.acked + std::min(lacks, room));
    }
    if (config_.forward_early && due) send_early();
    if (now_ - last_clock_sent_ >= kClockEveryUs || last_clock_sent_ == 0) {
        last_clock_sent_ = now_ ? now_ : 1;
        const double c = clock_ticks(now_);
        uint64_t bits;
        std::memcpy(&bits, &c, 8);
        for (const Remote& rm : remotes_) {
            body.clear();
            Writer w(body);
            w.u64(bits);
            if (rm.lead != 0) w.u8(static_cast<uint8_t>(rm.lead));
            if (!rm.gone && send_(rm.member, Channel::kUnreliable, kClock, body.data(), body.size())) ++stats_.messages_sent;
        }
    }
}

// the host: `count` complete ticks from `first` to one guest
void Lockstep::send_ticks(Remote& rm, uint32_t first, uint32_t count) {
    if (rm.trip_from == 0 && first + count > rm.trip_tick) {
        rm.trip_tick = first + count;
        rm.trip_from = now_;
    }
    std::vector<uint8_t> body;
    Writer w(body);
    w.u32(rm.next_needed);
    w.u32(first);
    w.u16(static_cast<uint16_t>(count));
    for (uint32_t t = first; t < first + count; ++t) {
        const std::vector<uint8_t>& rec = complete_.at(t);
        w.bytes(rec.data(), rec.size());
    }
    if (send_(rm.member, Channel::kUnreliable, kHostInputs, body.data(), body.size())) ++stats_.messages_sent;
}

// a guest that lacks more ticks than a message holds: it was away, or its round trip is long. The same message until it is acknowledged, as
// the others get, would give it a message's ticks every round trip, fewer than are played in that time. So the ticks not sent yet go out at
// once, some messages at a time, the last of them full (the newest ticks are sent again with those after them); what was lost on the way,
// when it shows
void Lockstep::send_many(Remote& rm, uint32_t room) {
    if (now_ - rm.acked_at >= kStuckUs) {
        rm.acked_at = now_;
        rm.sent_upto = rm.acked;
    }
    rm.sent_upto = std::max(rm.sent_upto, rm.acked);
    if (now_ - rm.more_at >= kMoreUs) {
        rm.more_at = now_;
        rm.more = kMoreMessages;
    }
    for (; rm.sent_upto < complete_upto_ && rm.more != 0; --rm.more) {
        const uint32_t first = std::min(rm.sent_upto, complete_upto_ - room);
        send_ticks(rm, first, room);
        rm.sent_upto = first + room;
    }
    if (now_ - rm.acked_at >= kLostUs && now_ - rm.first_at >= kFirstUs) {
        rm.first_at = now_;
        send_ticks(rm, rm.acked, room);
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
    early_.erase(early_.begin(), early_.lower_bound(complete_upto_));
    // (a guest's report later than that is not compared)
    while (host_hashes_.size() > kHashesKept) host_hashes_.erase(host_hashes_.begin());
    while (guest_hashes_.size() > kHashesKept) guest_hashes_.erase(guest_hashes_.begin());
}

}  // namespace rac::net
