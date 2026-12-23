// rac/world: the store (facts.h) on a toy game's memory, and two machines' worlds over a session (world_net.h): a bit one
// machine clears on its level reaches the other's save row; a fact for the loaded level reaches its working copy and the game's
// hook; an older echo does not undo a newer local change; a guest takes the host's rows that go back (kBits) at its join.
#include <rac/world/world_net.h>

#include <map>
#include <memory>

#include "check.h"

using namespace rac;
using world::Rule;

namespace {

struct Ram : world::Memory {
    std::map<uint32_t, uint32_t> words;
    uint32_t load(uint32_t a) const override {
        auto it = words.find(a);
        return it == words.end() ? 0 : it->second;
    }
    void store(uint32_t a, uint32_t v) override { words[a] = v; }
};

// rac1-like: a grow row (4 words per level, working copy at 0x1000), a bits row (8 words per level, working copy at 0x2000),
// a global row of the last writes, a row kept locally
std::vector<world::Row> rows() {
    return {{"doors", 0x100, 16, 4, 3, Rule::kGrow, true, 0x1000},
            {"gone", 0x200, 32, 8, 3, Rule::kBits, true, 0x2000},
            {"global", 0x400, 0, 2, 1, Rule::kLast, true, 0},
            {"mine", 0x500, 0, 1, 1, Rule::kGrow, false, 0}};
}

void test_store() {
    CHECK(!world::Facts({{"bad", 0x101, 16, 4, 2, Rule::kGrow}}).valid());
    CHECK(!world::Facts({{"overlap", 0x100, 8, 4, 2, Rule::kGrow}}).valid());
    CHECK(!world::Facts({{"global", 0x100, 0, 4, 2, Rule::kGrow}}).valid());
    Ram m;
    m.words[0x100 + 16] = 0x5;  // a saved door on level 1
    world::Facts f(rows());
    CHECK(f.valid());
    f.rebase(m);
    std::vector<world::Fact> out;
    f.harvest(m, out);
    CHECK(out.empty() && f.value(0, 1, 0) == 0x5);

    // a level loaded: its slice is read from the working copy, and the save row's copy of it is the game's checkpoint
    for (uint32_t w = 0; w < 8; ++w) m.words[0x2000 + 4 * w] = m.load(0x200 + 32 * 2 + 4 * w);
    f.enter(m, 2);
    m.words[0x2000 + 4] = 0x10;  // a moby gone for good on level 2, word 1
    f.harvest(m, out);
    CHECK(out.size() == 1 && out[0].row == 1 && out[0].level == 2 && out[0].word == 1 && out[0].changed() == 0x10);
    out.clear();
    m.words[0x200 + 64 + 4] = 0x10;  // the checkpoint
    f.harvest(m, out);
    CHECK(out.empty());

    // a fact for the loaded level: the save row, the working copy and the hook; for another level: the save row only
    std::vector<world::Fact> heard;
    f.on_fact_live = [&](const world::Fact& x) { heard.push_back(x); };
    CHECK(f.apply(m, 1, 2, 3, (0x3ull << 32) | 0x1));
    CHECK(m.load(0x200 + 64 + 12) == 0x1 && m.load(0x2000 + 12) == 0x1);
    CHECK(heard.size() == 1 && heard[0].level == 2 && heard[0].word == 3 && heard[0].value == 0x1);
    CHECK(f.apply(m, 0, 0, 0, 0x8));
    CHECK(m.load(0x100) == 0x8 && m.load(0x1000) == 0 && heard.size() == 1);
    CHECK(!f.apply(m, 0, 0, 0, 0x8));  // (nothing new)
    CHECK(f.apply(m, 2, 0, 1, 7) && heard.size() == 2);  // (a global row while a level is loaded)
    CHECK(f.apply(m, 2, 0, 1, 0) && m.load(0x404) == 0);  // (kLast: 0 is a value)
    CHECK(!f.apply(m, 9, 0, 0, 1) && !f.apply(m, 1, 3, 0, 1) && !f.apply(m, 1, 0, 8, 1));
    f.harvest(m, out);
    CHECK(out.empty());  // (what apply wrote is no fact of this machine's)

    // leaving: kDrop loses what the game did not save, kKeep keeps it
    m.words[0x2000 + 8] = 0x4;
    f.harvest(m, out);
    CHECK(out.size() == 1);
    out.clear();
    f.leave(m, world::Leave::kDrop);
    CHECK(f.level() == -1 && f.value(1, 2, 2) == 0 && m.load(0x200 + 64 + 8) == 0);
    f.enter(m, 2);
    m.words[0x2000 + 8] = 0x4;
    f.harvest(m, out);
    out.clear();
    f.leave(m, world::Leave::kKeep);
    CHECK(f.value(1, 2, 2) == 0x4 && m.load(0x200 + 64 + 8) == 0x4);
    f.harvest(m, out);
    CHECK(out.empty());
}

void test_pending() {
    Ram m;
    world::Facts f(rows());
    f.rebase(m);
    std::vector<world::Fact> out;
    CHECK(f.apply(m, 1, 0, 0, (0xffull << 32) | 0x3));
    m.words[0x200] = 0x1;  // this machine clears bit 1
    f.harvest(m, out);
    CHECK(out.size() == 1 && out[0].changed() == 0x2);
    // an echo older than the clear (bit 1 still set) does not set it again; its other bits do apply
    CHECK(f.apply(m, 1, 0, 0, (0xffffffffull << 32) | 0x7));
    CHECK(m.load(0x200) == 0x5);
    // the host's word that has the clear: heard
    CHECK(!f.apply(m, 1, 0, 0, (0xffffffffull << 32) | 0x5));
    for (int i = 0; i < world::Facts::kPendingFrames + 2; ++i) f.harvest(m, out);
    CHECK(m.load(0x200) == 0x5);
    // a later fact from elsewhere that disagrees: held back while this machine's change is fresh, then written
    m.words[0x200] = 0x4;
    out.clear();
    f.harvest(m, out);
    CHECK(out.size() == 1);
    CHECK(!f.apply(m, 1, 0, 0, (0xffffffffull << 32) | 0x5));
    for (int i = 0; i < world::Facts::kPendingFrames - 2; ++i) f.harvest(m, out);
    CHECK(m.load(0x200) == 0x4);
    for (int i = 0; i < 3; ++i) f.harvest(m, out);
    CHECK(m.load(0x200) == 0x5 && f.value(1, 0, 0) == 0x5);
    out.clear();
    f.harvest(m, out);
    CHECK(out.empty());
}

// two machines' worlds over a loopback session
net::SessionConfig config(std::string name, uint64_t seed) {
    net::SessionConfig c;
    c.endpoint.hello.game_id = 4;
    c.endpoint.hello.build = "world-test";
    c.endpoint.hello.capabilities = {{net::kCapabilityProgress, 1, true}, {"world:toy-1", 1, true}};
    c.endpoint.seed = seed;
    c.local_names = {std::move(name)};
    c.max_players = 4;
    return c;
}

struct Machine {
    Ram ram;
    std::unique_ptr<world::Facts> facts;
    std::unique_ptr<net::Session> session;
    std::unique_ptr<net::Progress> progress;
    std::unique_ptr<world::Link> link;
    std::vector<world::Fact> heard;
};

void test_session() {
    net::LoopbackNetwork network(7);
    uint64_t now = 1'000'000;
    Machine h, g;
    for (Machine* x : {&h, &g}) {
        x->facts = std::make_unique<world::Facts>(rows());
        x->facts->on_fact_live = [x](const world::Fact& f) { x->heard.push_back(f); };
    }
    // their saves before the session: the host's bits row on level 0 has bits 0 and 1; the guest's has bit 5 (the host's
    // world wins there) and a door the host has not opened (doors only grow: it stays, and reaches the host)
    h.ram.words[0x200] = 0x3;
    g.ram.words[0x200] = 0x20;
    g.ram.words[0x100 + 16] = 0x1;
    g.ram.words[0x500] = 0x9;  // (a row of its own: never sent)
    h.facts->rebase(h.ram);
    g.facts->rebase(g.ram);

    h.session = net::Session::host(network.create(), config("H", 1));
    g.session = net::Session::join(network.create(), config("G", 2), h.session->endpoint().transport().local_address(), now);
    auto step = [&] {
        now += 16'667;
        network.set_time(now);
        for (Machine* x : {&h, &g}) {
            x->session->update(now);
            net::SessionEvent e;
            while (x->session->poll(e))
                if (x->progress) x->progress->on_event(e);
            if (!x->progress) continue;
            std::vector<world::Fact> mine;
            x->facts->harvest(x->ram, mine);
            x->link->record(mine);
            x->progress->update(now);
            if (x == &g) x->link->adopt(x->ram);
            world::Incoming in;
            while (x->link->poll(in)) x->facts->apply(x->ram, in.row, in.level, in.word, in.value);  // (no room: at once)
        }
    };
    for (int i = 0; i < 40; ++i) step();
    h.session->set_ready(true);
    g.session->set_ready(true);
    for (int i = 0; i < 40; ++i) step();
    CHECK(h.session->start(1));
    for (int i = 0; i < 40; ++i) step();
    for (Machine* x : {&h, &g}) {
        x->progress = std::make_unique<net::Progress>(*x->session, net::ProgressConfig{world::progress_kinds(*x->facts)});
        CHECK(x->progress->valid());
        x->link = std::make_unique<world::Link>(*x->facts, *x->progress, x == &h);
    }
    for (int i = 0; i < 60; ++i) step();
    CHECK(g.link->adopt(g.ram));
    CHECK(g.ram.load(0x200) == 0x3 && h.ram.load(0x200) == 0x3);       // (the host's bits)
    CHECK(h.ram.load(0x110) == 0x1 && g.ram.load(0x110) == 0x1);       // (the guest's door)
    CHECK(h.ram.load(0x500) == 0 && g.ram.load(0x500) == 0x9);         // (its own)

    // the guest plays level 1, the host level 0; the guest clears bit 0 of level 0 (a switch's reset seen from elsewhere is
    // the same write), and gets something for good on its level; the host sees both, the first in its working copy and hook
    for (uint32_t w = 0; w < 8; ++w) h.ram.words[0x2000 + 4 * w] = h.ram.load(0x200 + 4 * w);
    for (uint32_t w = 0; w < 8; ++w) g.ram.words[0x2000 + 4 * w] = g.ram.load(0x200 + 32 + 4 * w);
    h.facts->enter(h.ram, 0);
    g.facts->enter(g.ram, 1);
    g.ram.words[0x200] = 0x2;
    g.ram.words[0x2000 + 4 * 7] = 0x80;
    h.heard.clear();
    for (int i = 0; i < 60; ++i) step();
    CHECK(h.ram.load(0x200) == 0x2 && h.ram.load(0x2000) == 0x2);
    CHECK(h.ram.load(0x200 + 32 + 28) == 0x80 && h.ram.load(0x2000 + 28) == 0);  // (level 1: not the loaded level's copy)
    CHECK(h.heard.size() == 1 && h.heard[0].row == 1 && h.heard[0].level == 0 && h.heard[0].changed() == 0x1);
    CHECK(g.ram.load(0x2000 + 28) == 0x80);  // (its own write, not undone by the echo)
    CHECK(h.progress->value(1, h.facts->id(1, 0, 0)) == ((0xffffffffull << 32) | 0x2));
}

}  // namespace

int main() {
    test_store();
    test_pending();
    test_session();
    return finish("world");
}
