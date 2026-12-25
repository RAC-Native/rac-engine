// rac::net's Presence (presence.h): service message types 28 .. 30 on the Session (online.md section 9.21 item 4).
#include "presence.h"

#include <algorithm>

#include "wire.h"

namespace rac::net {

namespace {

enum : uint32_t {
    kSet = 28,    // guest -> host, reliable: one entry (its member is the sender's)
    kTable = 29,  // host -> members, reliable: u32 version, u8 count, the entries
    kAsk = 30,    // guest -> host, reliable, empty: the table to it now (a Presence made after the host's last table came)
};
// an entry on the wire: u8 member, u8 room, i32 level, u8 state, u8 n, n bytes
constexpr size_t kMaxEntries = 250;

void write_entry(Writer& w, const PresenceEntry& e) {
    w.u8(e.member);
    w.u8(e.room);
    w.u32(static_cast<uint32_t>(e.level));
    w.u8(e.state);
    w.u8(static_cast<uint8_t>(e.info.size()));
    for (uint8_t b : e.info) w.u8(b);
}

bool read_entry(Reader& r, PresenceEntry& e) {
    e.member = r.u8();
    e.room = r.u8();
    e.level = static_cast<int32_t>(r.u32());
    e.state = r.u8();
    const uint8_t n = r.u8();
    if (!r.ok() || n > kMaxPresenceInfo) return false;
    e.info.resize(n);
    for (uint8_t i = 0; i < n; ++i) e.info[i] = r.u8();
    return r.ok();
}

}  // namespace

Presence::Presence(Session& session) : session_(session), host_(session.is_host()) {
    bool required = false;
    for (const Capability& c : session_.endpoint().config().hello.capabilities)
        required = required || (c.id == kCapabilityPresence && c.required);
    if (!required) error_ = "the session's Hello must require engine.presence";
}

const PresenceEntry* Presence::find(uint8_t member) const {
    for (const PresenceEntry& e : table_)
        if (e.member == member) return &e;
    return nullptr;
}

void Presence::host_put(const PresenceEntry& e) {
    auto it = std::find_if(table_.begin(), table_.end(), [&](const PresenceEntry& x) { return x.member == e.member; });
    if (it != table_.end()) {
        if (*it == e) return;
        *it = e;
    } else {
        if (table_.size() >= kMaxEntries) return;
        table_.insert(std::upper_bound(table_.begin(), table_.end(), e,
                                       [](const PresenceEntry& a, const PresenceEntry& b) { return a.member < b.member; }),
                      e);
    }
    ++version_;
    table_dirty_ = true;
}

void Presence::host_remove(uint8_t member) {
    auto it = std::find_if(table_.begin(), table_.end(), [&](const PresenceEntry& x) { return x.member == member; });
    if (it == table_.end()) return;
    table_.erase(it);
    ++version_;
    table_dirty_ = true;
}

void Presence::send_table(uint8_t to) {
    std::vector<uint8_t> body;
    Writer w(body);
    w.u32(version_);
    w.u8(static_cast<uint8_t>(table_.size()));
    for (const PresenceEntry& x : table_) write_entry(w, x);
    if (session_.send(to, Channel::kReliable, kTable, body.data(), body.size())) ++stats_.tables_sent;
}

void Presence::set(uint8_t room, int32_t level, uint8_t state, const std::vector<uint8_t>& info) {
    if (!valid()) return;
    PresenceEntry e;
    e.room = room;
    e.level = level;
    e.state = state;
    e.info.assign(info.begin(), info.begin() + static_cast<std::ptrdiff_t>(std::min(info.size(), kMaxPresenceInfo)));
    e.member = own_.member;
    if (own_set_ && e == own_) return;
    own_ = e;
    own_set_ = true;
    own_dirty_ = true;
}

bool Presence::on_event(const SessionEvent& e) {
    if (host_ && (e.kind == SessionEvent::Kind::kMemberLeft)) {
        if (valid()) host_remove(e.member);
        asks_.left(e.member);
        return false;
    }
    if (host_ && (e.kind == SessionEvent::Kind::kMemberJoined || e.kind == SessionEvent::Kind::kRosterChanged)) {
        table_dirty_ = valid();  // (a newcomer gets the table at once)
        return false;
    }
    if (e.kind != SessionEvent::Kind::kMessage || e.type < kSet || e.type > kAsk) return false;
    if (!valid()) return true;
    Reader r(e.data.data(), e.data.size());
    if (host_ && e.type == kSet) {
        PresenceEntry x;
        if (!read_entry(r, x) || r.left() != 0) {
            ++stats_.refused;
            return true;
        }
        if (x.member != e.member) {  // (a member sets its own entry only)
            ++stats_.refused;
            return true;
        }
        host_put(x);
    } else if (host_ && e.type == kAsk) {
        if (asks_.ask(e.member, now_)) send_table(e.member);
    } else if (!host_ && e.member == kHostMember && e.type == kTable) {
        const uint32_t version = r.u32();
        const uint8_t n = r.u8();
        if (!r.ok() || n > kMaxEntries) {
            ++stats_.refused;
            return true;
        }
        std::vector<PresenceEntry> t(n);
        for (PresenceEntry& x : t)
            if (!read_entry(r, x)) {
                ++stats_.refused;
                return true;
            }
        if (r.left() != 0) {
            ++stats_.refused;
            return true;
        }
        ++stats_.tables_received;
        table_ = std::move(t);
        version_ = version;
    } else {
        ++stats_.refused;
    }
    return true;
}

void Presence::update(uint64_t now_us) {
    now_ = now_us;
    if (!valid() || session_.ended()) return;
    const uint8_t me = session_.member();
    if (me == kNoMember) return;
    if (own_set_ && own_.member != me) {
        own_.member = me;
        own_dirty_ = true;
    }
    if (host_) {
        if (own_dirty_) host_put(own_);
        own_dirty_ = false;
        asks_.due(now_, [this](uint8_t member) { send_table(member); });
        if (!table_dirty_) return;
        send_table(kAllMembers);
        table_dirty_ = false;
        return;
    }
    if (!asked_) asked_ = session_.send(kHostMember, Channel::kReliable, kAsk, nullptr, 0);
    if (!own_dirty_) return;
    std::vector<uint8_t> body;
    Writer w(body);
    write_entry(w, own_);
    if (session_.send(kHostMember, Channel::kReliable, kSet, body.data(), body.size())) {
        ++stats_.sets_sent;
        own_dirty_ = false;
    }
}

}  // namespace rac::net
