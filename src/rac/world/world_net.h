#pragma once
// rac/world/world_net.h - the world's facts over a session (docs/world.md): rac::world::Facts linked to rac::net::Progress.
// Header-only: a game that includes it links rac::net and rac::world itself (a game without the net module keeps the store).
//
// Each row is a Progress kind (its index), each word an id (Facts::id). The rules are the same: kGrow is kOr, kMax kMax, kLast
// kLast, kBits kBits. Every machine of the session has the same rows (the game's own capability says so).
//
//   at the session's start (or a drop-in), after the store's rebase:
//       net::Progress progress(session, {world::progress_kinds(facts)});  world::Link link(facts, progress, host);
//   each frame:  harvest into `mine`; link.record(mine);  progress.on_event / update as progress.h says;
//                a guest: link.adopt(mem) until it says true (once the host's state has come)
//                while (link.poll(fact)) carry it to the tick the room agrees on, then facts.apply(mem, fact.row, ...)
#include <rac/net/progress.h>
#include <rac/world/facts.h>

#include <vector>

namespace rac::world {

inline std::vector<net::Merge> progress_kinds(const Facts& facts) {
    std::vector<net::Merge> kinds;
    for (const Row& r : facts.rows()) kinds.push_back(static_cast<net::Merge>(r.rule));
    return kinds;
}

// a fact for Facts::apply
struct Incoming {
    uint16_t row = 0, level = 0;
    uint32_t word = 0;
    uint64_t value = 0;
};

class Link {
public:
    // `host`: the session's host gives the session its whole world; a guest only what only grows (kGrow, kMax: merging it
    // takes nothing from anyone), and takes the host's for the rest
    Link(Facts& facts, net::Progress& progress, bool host) : facts_(facts), progress_(progress), adopted_(host) {
        for (uint16_t i = 0; i < facts_.rows().size(); ++i) {
            const Row& r = facts_.rows()[i];
            if (!r.shared) continue;
            const bool grows = r.rule == Rule::kGrow || r.rule == Rule::kMax;
            if (!host && !grows) continue;
            for (uint16_t l = 0; l < r.levels; ++l)
                for (uint32_t w = 0; w < r.words; ++w) {
                    const uint32_t v = facts_.value(i, l, w);
                    if (v) progress_.record(i, facts_.id(i, l, w), encode(r.rule, 0, v));
                }
        }
    }
    // this machine's facts (Facts::harvest)
    void record(const std::vector<Fact>& mine) {
        for (const Fact& f : mine) {
            const Row& r = facts_.rows()[f.row];
            if (r.shared) progress_.record(f.row, facts_.id(f.row, f.level, f.word), encode(r.rule, f.was, f.value));
        }
    }
    // a fact from another machine
    bool poll(Incoming& out) {
        net::ProgressEvent ev;
        while (progress_.poll(ev)) {
            uint16_t level;
            uint32_t word;
            if (ev.kind >= facts_.rows().size() || !facts_.split(ev.kind, ev.id, level, word)) continue;
            out = {ev.kind, level, word, ev.value};
            return true;
        }
        return false;
    }

    static uint64_t encode(Rule rule, uint32_t was, uint32_t value) {
        if (rule == Rule::kBits) return (uint64_t(was ^ value) << 32) | value;  // (the bits that changed)
        return value;
    }

    // a guest, once progress.synced(): the rows only the host decides (kLast, kBits) become the host's, word for word (a word
    // the host never wrote is 0 there). Once, at the join, before the room's first tick (docs/world.md: while the ship flies
    // in). True once done (the host: at once; a guest: false until the host's state has come)
    bool adopt(Memory& memory) {
        if (adopted_ || !progress_.synced()) return adopted_;
        adopted_ = true;
        for (uint16_t i = 0; i < facts_.rows().size(); ++i) {
            const Row& r = facts_.rows()[i];
            if (!r.shared || r.rule == Rule::kGrow || r.rule == Rule::kMax) continue;
            for (uint16_t l = 0; l < r.levels; ++l)
                for (uint32_t w = 0; w < r.words; ++w) {
                    const auto host = static_cast<uint32_t>(progress_.value(i, facts_.id(i, l, w)));
                    if (facts_.value(i, l, w) != host) facts_.apply(memory, i, l, w, (0xffffffffull << 32) | host);
                }
        }
        return true;
    }

private:
    Facts& facts_;
    net::Progress& progress_;
    bool adopted_ = false;
};

}  // namespace rac::world
