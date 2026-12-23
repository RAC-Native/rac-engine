#pragma once
// rac/world/facts.h - the games' shared world: facts (docs/world.md, phase 1).
//
// A fact is one 32-bit word of a save row the game describes: a level's doors and items (rac1's row 3004), its mobys gone
// for good (3005), the game's global flags (3006). The store keeps a copy of every row (the shadow) and each frame finds what
// the game changed (harvest()): this machine's own facts, for the store's other users (another level of the same game, the
// session through world_net.h). A fact from elsewhere is written back (apply()): into the save row, and when its level is
// the loaded one into the level's working copy too (for a game whose level works on a copy of its slice; rac1 has none: its
// game writes the rows themselves), then the game hears of it (on_fact_live) and makes the level show it (re-creates a moby
// that reads the flag only when it spawns; rac1 also copies a 3005 bit into its visit's bits at 0x1ba4d0).
//
// Each row has a merge rule (Rule, the same as rac::net::Merge): kGrow (bits only set), kMax (counters only rise), kLast
// (the last write) and kBits (bits set and cleared, by mask). The store is the same in single player: nothing is applied
// there, and a session can start at any moment from the shadow (world_net.h).
//
//   Facts facts({{"3004", 0x14c050, 16, 4, 59, Rule::kGrow, true, 0},
//                {"3005", 0x14c190, 256, 64, 29, Rule::kBits, true, 0}});
//   after a save is loaded:          facts.rebase(mem);              (its rows are not this machine's facts)
//   when a level is entered / left:  facts.enter(mem, level); ... facts.leave(mem, Leave::kKeep);
//   each frame, after the step:      facts.harvest(mem, mine);       (then world_net.h records them)
//   at the tick the room agreed on:  facts.apply(mem, row, level, word, value);
//
// Words are read and written through Memory, as the game reads them (the guest's order, whatever the host's): the store has
// no address of its own and keeps no pointer to the game's memory.
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace rac::world {

enum class Rule : uint8_t {
    kGrow = 0,  // bits only set (rac::net::Merge::kOr)
    kMax = 1,   // a counter that only rises (kMax)
    kLast = 2,  // the last write (kLast)
    kBits = 3,  // bits set and cleared, each by its own write (kBits: value = mask << 32 | bits)
};

// the game's memory, one aligned 32-bit word at a guest address
struct Memory {
    virtual ~Memory() = default;
    virtual uint32_t load(uint32_t address) const = 0;
    virtual void store(uint32_t address, uint32_t value) = 0;
};

struct Row {
    std::string name;     // for the logs and the docs ("3005")
    uint32_t base = 0;    // the save row of level 0 (a guest address, 4-aligned)
    uint32_t stride = 0;  // bytes from one level's slice to the next; 0: one slice for every level (global flags)
    uint32_t words = 0;   // words in a level's slice
    uint16_t levels = 1;  // slices (1 when stride is 0)
    Rule rule = Rule::kGrow;
    bool shared = true;   // false: the store keeps it, world_net.h never sends it (a mod's own session state)
    uint32_t live = 0;    // the loaded level's working copy of its slice (0: none, the game reads the save row itself)
};

// a change of one word: harvest()'s (this machine's) and on_fact_live's (from elsewhere)
struct Fact {
    uint16_t row = 0, level = 0;
    uint32_t word = 0;
    uint32_t was = 0, value = 0;
    uint32_t changed() const { return was ^ value; }
};

// what leave() does with the level's working copies (written by the game since enter(), not yet copied to the save row)
enum class Leave {
    kDrop,  // the game's own rule: what was not saved is lost (single player: the PS2's behaviour, byte for byte)
    kKeep,  // the facts stay: the shadow is written into the save row (with a session: the others have them already)
};

class Facts {
public:
    explicit Facts(std::vector<Row> rows);
    bool valid() const { return error_.empty(); }
    const std::string& error() const { return error_; }
    const std::vector<Row>& rows() const { return rows_; }

    // the rows as they are now become the shadow, without facts (a save was loaded, a new game started)
    void rebase(const Memory& memory);
    // a level is loaded (its working copies now hold its slices: the game copied them) / left
    void enter(const Memory& memory, int level);
    void leave(Memory& memory, Leave how);
    int level() const { return level_; }  // -1: none

    // what the game changed since the last harvest (or rebase), appended to `out`; the loaded level's slice is read from its
    // working copy where the row has one. Also counts down the words a remote fact must not undo yet (see apply())
    void harvest(Memory& memory, std::vector<Fact>& out);

    // a fact from elsewhere, in the row's rule's encoding (kBits: mask << 32 | bits, or the whole word as 0xffffffff << 32 |
    // word): merged with the shadow, written to the save row and to the working copy when its level is loaded. True when a
    // word changed. A bit (kBits) or a word (kLast) this machine changed in the last kPendingFrames harvests keeps this
    // machine's value until a fact agrees with it or the frames run out (then the last fact from elsewhere is written): a
    // remote echo older than the local change does not undo it for a frame
    bool apply(Memory& memory, uint16_t row, uint16_t level, uint32_t word, uint64_t value);
    static constexpr int kPendingFrames = 120;

    // called by apply() after both writes, for a word of the loaded level (or of a global row while a level is loaded)
    std::function<void(const Fact&)> on_fact_live;

    uint32_t value(uint16_t row, uint16_t level, uint32_t word) const;
    // Progress's id of a word, and back
    uint32_t id(uint16_t row, uint16_t level, uint32_t word) const { return uint32_t(level) * rows_[row].words + word; }
    bool split(uint16_t row, uint32_t id, uint16_t& level, uint32_t& word) const;

private:
    uint32_t save_address(const Row& r, uint16_t level, uint32_t word) const;
    bool loaded(const Row& r, uint16_t level) const;
    uint32_t read(const Memory& memory, const Row& r, uint16_t level, uint32_t word) const;
    void write(Memory& memory, uint16_t row, uint16_t level, uint32_t word, uint32_t value);
    size_t at(uint16_t row, uint16_t level, uint32_t word) const { return offset_[row] + size_t(level) * rows_[row].words + word; }

    std::vector<Row> rows_;
    std::vector<size_t> offset_;
    std::vector<uint32_t> shadow_;
    struct Pending {
        uint32_t mask = 0, bits = 0;  // this machine's (kLast: mask 0xffffffff)
        int frames = 0;
        uint32_t remote_mask = 0;     // bits a fact from elsewhere set otherwise meanwhile: written when the frames run out
        uint32_t remote_value = 0;
    };
    std::map<size_t, Pending> pending_;
    int level_ = -1;
    std::string error_;
};

}  // namespace rac::world
