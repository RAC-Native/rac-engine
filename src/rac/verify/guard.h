// rac/verify/guard.h - the bridge guard: a run-time watch over ranges of the emulated memory, to prove that nothing reads or writes a
// range whose object moved to native storage any more, and to measure what a static scan of the sources cannot see (addresses
// computed at run time, a record's address passed as a parameter, data reached through pointers).
//
// The core: the ranges, the census and the trap. The game gives the rest (GuardGame): its built-in range sets, its map from the
// addresses a range is written in to the level in memory's, the names of its memory accessors, its anchor function; and it
// calls guard_access at every access its emulated memory resolves while the guard is on.
//   <PREFIX>BRIDGE_GUARD=census[:<file>]  counts each access to a range by (range, read / write / pointer, calling function), never
//                    stopping; the counts live in a file mapped into memory (default bridge_census.bin), complete however the
//                    process ends; tools/bridge/guard_report.py names the functions and sums them (Linux only)
//   <PREFIX>BRIDGE_GUARD=trap  the first access by code outside a BridgeScope prints the address, the range, the kind and a
//                    backtrace, and aborts
//   <PREFIX>BRIDGE_RANGES=<file>, or the game's built-in sets by name (comma-separated). A file has a range a line, `#` a
//                    comment, addresses in hex:
//       name lo hi   the map's addresses [lo, hi): the level in memory's copy, again when the map changes
//       name! lo hi  an absolute range: never translated
//                    A name on several lines is one range of several pieces; ranges must not overlap (the earlier keeps the bytes).
//   <PREFIX>BRIDGE_VERBOSE  the ranges' pieces printed at each change of the map
//
// The census file's layout, read by tools/bridge/guard_report.py (host byte order; `bom` says which):
//   0x000  "R1BGUARD"  u32 bom 0x01020304  u32 version 1  u32 header bytes  u32 slots  u32 ranges  u32 flags
//   0x020  u64 the anchor's address in this run  u64 hits dropped (the table was full)
//   0x030  the anchor's symbol name (64 bytes)  0x070 the executable (512 bytes)  0x270 the ranges asked for (256 bytes)
//   0x3f0  u64 the unwindings made to find a caller past the accessors  u64 the accesses counted
//   0x400  the ranges' names, 48 bytes each, by id
//   header bytes on: `slots` slots of (u64 key, u64 count); key 0 is an empty slot. key = caller << 16 | range id << 3 |
//   scoped << 2 | kind, the caller being the calling function's start minus the anchor's address, as a 48-bit two's
//   complement number: the report adds the anchor's address in the binary's symbol table.
// The caller: the first function on the stack, from the access's `caller` up, that is not a memory accessor.
//
// With the knob RAC_KNOB_GUARD_FULL 1 (src/rac/verify/CMakeLists.txt) the guard has more (GuardExtra and the functions after it): ranges
// derived from tables in memory (`name@ table` in a file), lent words, the callers found by call frame (`cfa`) and on macOS too, the
// census on every system (Windows: written at a normal exit only) with its whole table used and every access counted, a mode of
// the game's own. Without it those functions are not there: a game that calls them does not link.
//
// From src/game/bridge/guard.{h,cpp} of rac3-native-game dd030f3, where they came from rac1-native-game (native/1.0, 9fa51610).
// RAC_KNOB_GUARD_FULL's part: rac1's, native/1.0 dad0add0.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rac::verify {

// an access's kind, as the census's keys hold it: a read, a write, or a host pointer taken (read or written through it)
enum class GuardAccess : uint8_t { Read = 1, Write = 2, Pointer = 3 };

// what the game gives the guard
struct GuardGame {
    const char* default_ranges;                        // BRIDGE_RANGES unset
    const char* set_names;                             // the built-in sets, for the message about a name that is not one
    std::string (*set)(const std::string& name);       // a built-in set's ranges, written as a file's; empty: no such set
    uint32_t (*address)(uint32_t a);                   // a range's address on the level in memory (0: not on it)
    uint32_t (*generation)();                          // changes whenever `address` may answer otherwise
    bool (*accessor)(const char* symbol);              // a mangled name is a memory accessor's: its accesses count for its caller
    const char* anchor_name;                           // a function of the program's own, never inlined, its name as in the symbol
    const void* anchor;                                // table (<game>_bridge_guard_anchor): the census's callers are offsets from it
};

// BRIDGE_GUARD and BRIDGE_RANGES read, the guard set up: true when it is on, and from then the game calls guard_access (once,
// before the host's other threads)
bool guard_init(const GuardGame& game);
bool guard_on();

// an access of `size` bytes (0: through a pointer) at the resolved address `addr`, by the code that called the memory's slow path from
// `caller` (that slow path's return address; `cfa` its call frame address, __builtin_dwarf_cfa(): used with RAC_KNOB_GUARD_FULL)
void guard_access(uint32_t addr, uint32_t size, GuardAccess kind, const void* caller, const void* cfa);

// ---- RAC_KNOB_GUARD_FULL 1 only ----
struct GuardRange {
    uint32_t lo, hi;  // [lo, hi)
};
// (GuardExtra::derive_named) a derived piece under a range name of its own: the census counts it as that range, made the
// first time the name comes (and added to the file's names), so one name can stand for the same word of every object a table
// holds (a moby's field on every moby); empty: the table's range (`name@ table`'s name)
struct GuardNamedRange {
    uint32_t lo, hi;  // [lo, hi)
    std::string name;
};

// a mode of the game's own, BRIDGE_GUARD=<name>[:<file>]: no ranges; its file is the census's with its own magic, version, slots
// and names, which the game fills
struct GuardMode {
    const char* name;
    const char* default_file;
    const char* file_kind;       // "the <file_kind> file ... cannot be made"
    const char* magic;           // 8 bytes
    uint32_t version;
    uint32_t slots, slot_words;  // (words of 8 bytes)
    const char* const* names;    // the header's names (0x400)
    int name_count;
    void (*started)(uint8_t* file, uint64_t* slots, const char* path);  // the file is mapped: the mode is on
    bool (*wants)(uint32_t addr);
    void (*access)(uint32_t addr, uint32_t size, GuardAccess kind, const void* caller, const void* cfa);  // (its own reads are not seen)
};

struct GuardExtra {
    int (*level)() = nullptr;                                            // the level's number, for the log
    bool (*derived)(const std::string& table) = nullptr;                 // `name@ table`: there is such a table
    // its contents now, at the memory's own addresses, and the words they were read from: called again when those are
    // written (`sources`: added to), when the generation changes, and every 2^20 accesses of a thread
    void (*derive)(const std::string& table, std::vector<GuardRange>& pieces, std::vector<GuardRange>& sources) = nullptr;
    void (*accessors)(void (*add)(const void* function)) = nullptr;      // accessors known by address, besides the named ones
    const GuardMode* mode = nullptr;                                     // (kept by the game)
    // (optional) as derive, each piece with its range's name: used instead of derive when given
    void (*derive_named)(const std::string& table, std::vector<GuardNamedRange>& pieces, std::vector<GuardRange>& sources) = nullptr;
};
bool guard_init(const GuardGame& game, const GuardExtra& extra);

// the function an access counts for, as the census's keys hold it (48 bits, from the anchor): for GuardMode::access
uint64_t guard_caller(const void* caller, const void* cfa);

// An object's words lent to the emulated memory for now: whether every byte of an access (size 0: its first byte) lies in words the
// object reads and writes there at this moment. The trap lets such an access pass; the census counts it. Up to four, each
// registered once (before the host's other threads start).
using GuardLentFn = bool (*)(uint32_t addr, uint32_t size);
void guard_lent(GuardLentFn fn);
// ---- (RAC_KNOB_GUARD_FULL) ----

// While one is alive on a thread, that thread's accesses to guarded ranges are not trapped and are counted apart (the
// census's lower-case kinds): the bridge's mirror writers, which keep the EE bytes of a migrated object for the readers
// left, run inside one. Nests.
class BridgeScope {
public:
    BridgeScope();
    ~BridgeScope();
    BridgeScope(const BridgeScope&) = delete;
    BridgeScope& operator=(const BridgeScope&) = delete;
};

}  // namespace rac::verify
