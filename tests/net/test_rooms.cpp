// rac/net/lockstep.h, rooms (online.md 9.21, free mode's F2): several locksteps in one session, each over some of its members.
// Four machines (H the session's host, A, B, C), two rooms at once: room 1 {H, A} hosted by H, room 2 {B, C} hosted by B (a
// guest: its messages to C pass through H). Each room's machines compute the same state, equal to a one-machine run fed only
// its members' inputs; then C moves from room 2 to room 1 (B dismisses it, H admits it at a tick T and holds, C takes room 1's
// state at T): room 1 goes on with three, room 2 with B alone, every machine of a room the same. A room never sees another's
// records (each room's hashes equal its own members' reference).
#include <rac/net/lockstep.h>

#include <algorithm>
#include <memory>
#include <random>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;
constexpr size_t kInput = 4;
constexpr size_t kSlots = 4;
constexpr uint32_t kDelay = 4;

struct Sim {  // (test_lockstep.cpp's toy)
    std::vector<int32_t> x, y, hp;
    uint64_t rng = 0x5eed;
    explicit Sim(size_t slots) : x(slots, 0), y(slots, 0), hp(slots, 100) {}
    void step(const std::vector<uint8_t>& in) {
        const size_t n = x.size();
        for (size_t s = 0; s < n; ++s) {
            const auto* p = in.data() + s * kInput;
            x[s] += static_cast<int8_t>(p[0]);
            y[s] += static_cast<int8_t>(p[1]);
            if (p[2] & 1) hp[(rng >> 33) % n] -= 1 + static_cast<int32_t>(s);
            rng = rng * 6364136223846793005ull + 1442695040888963407ull + p[0] * 31u + p[1] * 7u + p[2];
        }
    }
    uint64_t hash() const {
        uint64_t h = 1469598103934665603ull;
        auto mix = [&](uint64_t v) {
            for (int i = 0; i < 8; ++i) h = (h ^ ((v >> (8 * i)) & 0xff)) * 1099511628211ull;
        };
        for (size_t s = 0; s < x.size(); ++s) {
            mix(static_cast<uint32_t>(x[s]));
            mix(static_cast<uint32_t>(y[s]));
            mix(static_cast<uint32_t>(hp[s]));
        }
        mix(rng);
        return h;
    }
};

void press(uint8_t member, uint32_t tick, uint8_t* out) {
    uint64_t z = (static_cast<uint64_t>(member) << 40) ^ tick;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    out[0] = static_cast<uint8_t>(z);
    out[1] = static_cast<uint8_t>(z >> 8);
    out[2] = static_cast<uint8_t>(z >> 16) & 1;
    out[3] = 0;
}

SessionConfig config(std::string name, uint64_t seed) {
    SessionConfig c;
    c.endpoint.hello.game_id = 4;
    c.endpoint.hello.build = "rooms-test";
    c.endpoint.hello.capabilities = {{kCapabilityLockstep, 1, true}, {"sim:toy-1", 1, true}};
    c.endpoint.seed = seed;
    c.local_names = {std::move(name)};
    c.max_players = kSlots;
    return c;
}

struct Machine {
    std::unique_ptr<Session> session;
    std::unique_ptr<Lockstep> ls;
    std::unique_ptr<Sim> sim;
    std::vector<uint64_t> hashes;  // by tick of its current room
    uint8_t room = 0;
    bool alive = false;            // (stepping its room)
    std::vector<std::pair<uint32_t, uint8_t>> desyncs;
};

bool generations = false;
LateRecords* late = nullptr;  // (the hosts go on without a member that is late)
LockstepConfig room_config(uint8_t room, uint8_t host, std::vector<uint8_t> members, bool join = false) {
    LockstepConfig c{kInput, kDelay, 30};
    c.capacity = kSlots;
    c.generations = generations;
    c.room = room;
    c.room_host = host;
    c.room_members = std::move(members);
    c.room_join = join;
    c.late = late;
    c.wait_us = late != nullptr ? 100'000 : 0;
    return c;
}

struct World {
    LoopbackNetwork net;
    uint64_t now = 1'000'000;
    std::vector<Machine> m;
    explicit World(uint64_t seed) : net(seed) {}

    void lobby() {
        m.resize(4);
        m[0].session = Session::host(net.create(), config("H", 1));
        const Address at = m[0].session->endpoint().transport().local_address();
        for (size_t i = 1; i < 4; ++i) {
            m[i].session = Session::join(net.create(), config(std::string(1, static_cast<char>('A' + i - 1)), 1 + i), at, now);
            for (int k = 0; k < 20; ++k) step_sessions();  // (one at a time: members 1, 2, 3 in order)
        }
        for (auto& x : m) x.session->set_ready(true);
        for (int i = 0; i < 40; ++i) step_sessions();
        CHECK(m[0].session->start(3));
        for (int i = 0; i < 40; ++i) step_sessions();
        for (size_t i = 0; i < 4; ++i) CHECK(m[i].session->member() == i);
    }
    void step_sessions() {
        now += kStep;
        net.set_time(now);
        for (auto& x : m) {
            if (!x.session) continue;
            x.session->update(now);
            SessionEvent e;
            while (x.session->poll(e)) {
            }
        }
    }
    void enter(Machine& x, uint8_t room, uint8_t host, std::vector<uint8_t> members, bool join = false) {
        x.ls = std::make_unique<Lockstep>(*x.session, room_config(room, host, std::move(members), join));
        if (generations) {
            for (uint8_t m = 0; m < 4; ++m)
                x.ls->bind_generation(m, 1000 * room + (x.session->member() == host ? m : x.session->member()));
        }
        CHECK(x.ls->valid());
        if (!x.ls->valid()) std::fprintf(stderr, "room %d: %s\n", room, x.ls->error().c_str());
        x.room = room;
        x.sim = std::make_unique<Sim>(kSlots);
        x.hashes.clear();
        x.alive = !join;
    }
    void frame() {
        now += kStep;
        net.set_time(now);
        for (auto& x : m) {
            if (!x.ls) {  // (between rooms: its session still pumped)
                x.session->update(now);
                SessionEvent e;
                while (x.session->poll(e)) {
                }
                continue;
            }
            x.ls->update(now);
            SessionEvent e;
            while (x.ls->poll(e)) {
            }
            if (!x.alive) continue;
            // (with `late` a host always has a next tick to give: one a frame, as a game does, or some when it is behind)
            int left = late == nullptr ? 1'000 : x.ls->behind() != 0 ? 4 : 1;
            const auto give = [&] {
                uint8_t in[kInput];
                press(x.session->member(), x.ls->input_tick(), in);
                CHECK(x.ls->submit(in));
            };
            if (x.ls->needs_input()) give();
            std::vector<uint8_t> all;
            while (left-- > 0 && x.ls->advance(all)) {
                const uint32_t t = x.ls->tick() - 1;
                x.sim->step(all);
                x.hashes.push_back(x.sim->hash());
                if (x.ls->checksum_due(t)) x.ls->report_checksum(t, x.sim->hash());
                if (late != nullptr && left != 0 && x.ls->needs_input()) give();
            }
            uint32_t dt;
            uint8_t dm;
            while (x.ls->poll_desync(dt, dm)) x.desyncs.push_back({dt, dm});
        }
    }
};

// a room's run on one machine: its members' inputs from the delay (each from its tick `from`, zeros after `to`)
struct Who {
    uint8_t member;
    uint32_t from = 0, to = 0xffffffffu;
};
std::vector<uint64_t> reference(const std::vector<Who>& who, size_t ticks) {
    Sim sim(kSlots);
    std::vector<uint64_t> out;
    for (uint32_t t = 0; t < ticks; ++t) {
        std::vector<uint8_t> in(kSlots * kInput, 0);
        if (t >= kDelay)
            for (const Who& w : who)
                if (t >= w.from && t < w.to) press(w.member, t, in.data() + w.member * kInput);  // (slot = member here)
        sim.step(in);
        out.push_back(sim.hash());
    }
    return out;
}

bool same_prefix(const std::vector<uint64_t>& a, const std::vector<uint64_t>& b, size_t n) {
    if (a.size() < n || b.size() < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (a[i] != b[i]) return false;
    return true;
}

void test_two_rooms_and_a_move(uint64_t seed) {
    World w(seed);
    w.lobby();
    w.net.set_conditions({25'000, 15'000, 0.08, 0.04});
    w.enter(w.m[0], 1, 0, {0, 1});
    w.enter(w.m[1], 1, 0, {0, 1});
    w.enter(w.m[2], 2, 2, {2, 3});
    w.enter(w.m[3], 2, 2, {2, 3});
    for (int f = 0; f < 4000 && (w.m[0].hashes.size() < 300 || w.m[3].hashes.size() < 300); ++f) w.frame();
    // each room alone: its members' inputs only
    const auto ref1 = reference({{0}, {1}}, 300), ref2 = reference({{2}, {3}}, 300);
    CHECK(same_prefix(w.m[0].hashes, ref1, 300) && same_prefix(w.m[1].hashes, ref1, 300));
    CHECK(same_prefix(w.m[2].hashes, ref2, 300) && same_prefix(w.m[3].hashes, ref2, 300));

    // C moves: out of room 2 (B carries on alone), into room 1 by drop-in at H's first incomplete tick
    CHECK(w.m[2].ls->dismiss(3));
    const size_t left_at = w.m[3].hashes.size();
    w.enter(w.m[3], 1, 0, {}, true);
    CHECK(w.m[3].ls->waiting());
    CHECK(w.m[0].ls->admit(3));
    CHECK(!w.m[0].ls->admit(3));  // (already in)
    CHECK(!w.m[1].ls->admit(3));  // (not the room's host)
    uint32_t join_tick = 0;
    bool released = false;
    for (int f = 0; f < 6000 && (!released || w.m[3].hashes.size() < join_tick + 300 || w.m[1].hashes.size() < join_tick + 300 ||
                                 w.m[2].hashes.size() < left_at + 300); ++f) {
        w.frame();
        SlotEvent se;
        while (w.m[0].ls->poll_slot_event(se)) {
            CHECK(se.member == 3 && se.slots.size() == 1 && se.slots[0] == 3);
            join_tick = se.tick;
        }
        if (!released && w.m[0].ls->holding() && !w.m[3].ls->waiting()) {  // (the game's transfer: room 1's state at T)
            CHECK(w.m[3].ls->tick() == join_tick);
            *w.m[3].sim = *w.m[0].sim;
            w.m[3].hashes.assign(w.m[0].hashes.begin(), w.m[0].hashes.end());
            w.m[3].alive = true;
            w.m[0].ls->release();
            released = true;
        }
    }
    CHECK(released);
    CHECK(join_tick >= 300);
    // room 1 with three from T; every member the same, and the reference
    const size_t n1 = std::min({w.m[0].hashes.size(), w.m[1].hashes.size(), w.m[3].hashes.size()});
    CHECK(n1 >= join_tick + 200);
    const auto ref1b = reference({{0}, {1}, {3, join_tick}}, n1);
    CHECK(same_prefix(w.m[0].hashes, ref1b, n1));
    CHECK(same_prefix(w.m[1].hashes, ref1b, n1));
    CHECK(same_prefix(w.m[3].hashes, ref1b, n1));
    // room 2: B alone after C's last records (the tick B's host stopped taking them: the same on B's one machine, so only
    // its continuity is checked: its first 300 as before, and no desync)
    CHECK(same_prefix(w.m[2].hashes, ref2, 300));
    CHECK(w.m[2].hashes.size() >= left_at + 300);
    for (auto& x : w.m) CHECK(x.desyncs.empty());
}

// Keep the same transport, roster and numeric room for every lifetime.
// Leave the prior admission on the wire when the replacement starts.
void test_recycled_stream() {
    World w(77);
    w.lobby();
    std::mt19937 rng(0xc0ffee);
    auto& host = w.m[0];
    auto& guest = w.m[1];
    for (uint64_t cycle = 1; cycle <= 1000; ++cycle) {
        w.net.set_conditions({rng() % 20000, rng() % 8000, 0.02, 0.01});
        w.enter(host, 1, 0, {0});
        w.enter(guest, 1, 0, {}, true);
        host.ls->bind_generation(1, cycle * 2);
        guest.ls->bind_generation(0, cycle * 2 + 1);
        CHECK(host.ls->admit(1));
        CHECK(host.ls->dismiss(1));
        host.ls->bind_generation(1, 0);
        CHECK(!host.ls->admit(1));
        host.ls->release();
        for (int i = 3 + rng() % 7; i; --i) w.frame();
        CHECK(guest.ls->waiting());
        host.ls->bind_generation(1, cycle * 2 + 1);
        CHECK(host.ls->admit(1));
        for (int i = 0; i < 300 && (guest.ls->waiting() || !host.ls->holding()); ++i) w.frame();
        const auto join = host.ls->tick();
        CHECK(!guest.ls->waiting() && host.ls->holding() && join == guest.ls->tick());
        *guest.sim = *host.sim;
        guest.hashes = host.hashes;
        guest.alive = true;
        host.ls->release();
        const auto until = join + 5 + rng() % 12;
        for (int i = 0; i < 300 && host.ls->tick() < until; ++i) w.frame();
        CHECK(host.ls->tick() >= until && host.ls->resync());
        uint32_t t = 0, u = 0;
        CHECK(host.ls->poll_resync(t));
        for (int i = 0; i < 300 && (!host.ls->holding() || guest.ls->tick() < t); ++i) w.frame();
        for (int i = 0; i < 300 && !guest.ls->poll_resync(u); ++i) w.frame();
        CHECK(u == t && guest.ls->tick() == t && host.ls->tick() == t);
        CHECK(same_prefix(host.hashes, guest.hashes, t));
        CHECK(same_prefix(host.hashes, reference({{0}, {1, join}}, t), t));
        guest.sim->rng ^= rng();  // repair the guest at the held tick
        *guest.sim = *host.sim;
        host.ls->release();
        for (int i = 0; i < 300 && guest.ls->tick() < t + 3; ++i) w.frame();
        CHECK(same_prefix(host.hashes, guest.hashes, t + 3));
        CHECK(host.ls->dismiss(1));
        CHECK(host.desyncs.empty() && guest.desyncs.empty());
    }
}

// A member that plays nothing for longer than most_behind leaves the room, not the session: the room's host tells its game, once, and goes on.
// It may enter again.
void test_left_behind() {
    struct Nothing : LateRecords {
        void reset(size_t) override {}
        void in_time(size_t, uint8_t*) override {}
        void too_late(size_t, const uint8_t*) override {}
        void stand_in(size_t, uint8_t* record) override { std::fill_n(record, kInput, uint8_t{0}); }
    } nothing;
    late = &nothing;
    World w(31);
    w.lobby();
    w.net.set_conditions({10'000, 4'000, 0.02, 0.01});
    auto& host = w.m[2];  // (a guest of the session hosts the room: to B its messages pass through H)
    auto& guest = w.m[3];
    w.enter(host, 2, 2, {2, 3});
    w.enter(guest, 2, 2, {2, 3});
    host.ls->may_go_on_without(3, true);
    for (int f = 0; f < 900; ++f) w.frame();
    CHECK(guest.hashes.size() > 780 && same_prefix(host.hashes, guest.hashes, guest.hashes.size()));
    guest.alive = false;
    const size_t at = host.hashes.size();
    int left = 0;
    uint8_t member = 0;
    for (int f = 0; f < 900; ++f) {
        w.frame();
        while (host.ls->poll_left_behind(member)) {
            CHECK(member == 3 && host.hashes.size() - at >= 580 && host.hashes.size() - at <= 620);
            ++left;
        }
    }
    CHECK(left == 1 && host.ls->stats().left_behind == 1 && host.hashes.size() - at > 880);
    CHECK(!host.ls->generation(3) && w.m[0].session->roster().players.size() == 4 && !guest.session->ended());
    w.enter(guest, 2, 2, {}, true);
    guest.ls->bind_generation(2, 9000);
    host.ls->bind_generation(3, 9000);
    CHECK(host.ls->admit(3));
    for (int i = 0; i < 300 && (guest.ls->waiting() || !host.ls->holding()); ++i) w.frame();
    CHECK(!guest.ls->waiting() && host.ls->holding() && host.ls->tick() == guest.ls->tick());
    *guest.sim = *host.sim;
    guest.hashes = host.hashes;
    guest.alive = true;
    host.ls->release();
    const size_t join = host.hashes.size();
    for (int f = 0; f < 600; ++f) w.frame();
    CHECK(guest.hashes.size() > join + 500 && same_prefix(host.hashes, guest.hashes, std::min(host.hashes.size(), guest.hashes.size())));
    CHECK(host.desyncs.empty() && guest.desyncs.empty() && !host.ls->poll_left_behind(member));
    late = nullptr;
}

void test_room_needs() {
    World w(9);
    w.lobby();
    Lockstep no_capacity(*w.m[1].session, LockstepConfig{kInput, kDelay, 30, 0, true, 16'667, 0, true, 1, 1, {1}});
    CHECK(!no_capacity.valid());
    Lockstep not_member(*w.m[2].session, room_config(1, 1, {1}));
    CHECK(!not_member.valid());
    Lockstep fine(*w.m[1].session, room_config(1, 1, {1}));
    CHECK(fine.valid() && fine.room() == 1);
    CHECK(!fine.admit(9));  // (no such member)
}

}  // namespace

int main() {
    test_room_needs();
    for (uint64_t seed : {21ull, 22ull, 23ull}) test_two_rooms_and_a_move(seed);
    generations = true;
    test_two_rooms_and_a_move(24);
    test_recycled_stream();
    test_left_behind();
    World w(78);
    w.lobby();
    LockstepConfig config{kInput, kDelay, 30};
    config.capacity = kSlots;
    Lockstep legacy(*w.m[0].session, config);
    CHECK(!legacy.dismiss(1));
    config.generations = true;
    Lockstep scoped(*w.m[0].session, config);
    scoped.bind_generation(1, 200);
    CHECK(scoped.dismiss(1) && !scoped.generation(1) && !scoped.dismiss(1));
    scoped.bind_generation(1, 201);
    CHECK(scoped.admit(1) && scoped.dismiss(1));
    scoped.release();
    return finish("net_rooms");
}
