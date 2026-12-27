#pragma once
// rac/ps2/ee_memory.h — the EE's memory: the RAM and the scratchpad, the accessors the generated units and the ports use, the
// journal (stage A5, docs/a5.md). The union of rac3's (56bb808) and rac1's (9ac87129). Each variant is a definition the
// target rac::ps2 passes from the game's knobs (src/rac/ps2/CMakeLists.txt), since the generated units include this header
// and its inline accessors are their hot path. None set: rac3's code.
//   RAC_PS2_EE_SESSION    (RAC_KNOB_EE_SESSION 1, rac1) a custom-level session's RAM (ee_session_memory ...), the bridge
//                         guard's scratchpad switch (g_spr_fast in the inline paths), ee_journal_unsaved
//   RAC_PS2_EE_ACCESSORS  (RAC_KNOB_EE_ACCESSORS) 0 rac3's ee_read / ee_write; 1 rac1's, declared inline with the null error
//                         out of line; 2 rac1's forced inline (RAC_PS2_HOT_INLINE always_inline: rac/ps2/hot_inline.h)
//   RAC_PS2_EE_WORDS_BE   (RAC_KNOB_EE_WORDS_BE 1, a big-endian host: rac1's Wii U) EE memory as host-native 32-bit words: the
//                         byte-order helpers below move bytes and halfwords, ee_read / ee_write swizzle (rac1 port/wiiu's form)
//   RAC_PS2_EE_DIRECT_BASE (RAC_KNOB_EE_DIRECT_BASE, rac1's Wii U; with EE_SESSION and EE_WORDS_BE) the RAM and the scratchpad at a
//                         fixed place, the PS2's address a at the host's a + this: an access is one load or store, nothing tested
//                         ("The direct form" below)
// The definitions are still each game's ee_memory.cpp until the engine's takes both (docs/a5.md).
#include <rac/ps2/ns.h>
#include <rac/ps2/ee_types.h>
#include <rac/ps2/hot_inline.h>
#include <cstring>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace RAC_PS2_NS {

// --- SPR constants ---
inline constexpr u32 SPR_BASE = 0x70000000u;
inline constexpr size_t SPR_SIZE = 0x4000;

// The host's bytes after the RAM's end and after the scratchpad's. The inline paths test only where an access starts: one of up to
// this many bytes (any scalar, quadword or small record) that runs past the end lands here and not on the host's own memory.
// They are no EE address: a longer access goes through ee_ram_ptr_range, which refuses one that does not fit.
inline constexpr size_t EE_SLACK = 256;

// Initialize the virtual memory buffers (RAM and scratchpad).
void init_memory();

// Free virtual memory resources.
void shutdown_memory();

// Resolve a 32-bit virtual address to a host pointer.
// Returns nullptr if address is null, and throws if address is out of range.
// (the common cases - RAM below 64 MB outside a journal, the scratchpad - inline; every other case, the same
// rules as before, in ee_ram_ptr_slow. With RAC_PS2_EE_SESSION, rac1's bridge guard (<PREFIX>BRIDGE_GUARD) turns the
// inline cases off while it is on, so that every access reaches ee_ram_ptr_slow: off, the inline code is the same)
namespace ee_detail {
extern u8* g_ram;             // the RAM block (nullptr before init_memory)
extern u8* g_spr;             // the scratchpad (for host code that addresses it directly: world_cull_hand.h, moby_draw_hand.cpp)
#if defined(RAC_PS2_EE_SESSION) && RAC_PS2_EE_SESSION
extern u8* g_spr_fast;        // the scratchpad for the inline paths below: g_spr, or nullptr (none yet, the bridge guard on)
#define RAC_PS2_SPR_INLINE ee_detail::g_spr_fast
#else
#define RAC_PS2_SPR_INLINE ee_detail::g_spr
#endif
extern u32 g_fast_last;       // the last RAM address reached inline: 64 MB - 1, or 0 (no inline RAM: none yet, a journal on,
                              // the bridge guard on)
extern u32 g_read_last;       // the same for reads (ee_read): a read is never journaled, so 64 MB - 1 once the RAM exists (0
                              // while the bridge guard is on)
extern const u8* g_jseen;     // while a journal is on: per 4 KB page, saved (one more entry, always set, past the last page)
#if defined(RAC_PS2_EE_SESSION) && RAC_PS2_EE_SESSION
extern u32 g_game_end;        // ee_game_ram_end's
extern u32 g_mirror_mask;     // the mirrors' fold: 32 MB - 1, or a session's RAM size - 1
#endif
}  // namespace ee_detail

#if defined(RAC_PS2_EE_SESSION) && RAC_PS2_EE_SESSION
// ---- A custom-level session's memory (rac1's docs/open-engine.md) ----
// The original's EE memory is 64 MB: the PS2's 32 MB, and the host's areas above them (runtime/level/host_layout.h). A
// custom-level session grows it (256 MB by default: ee_session_ram_max) for the session heap at 0x04000000 and up; the
// pages cost memory only once touched. Nothing changes while no session's memory is on: the inline accessors' limits,
// the mirrors' 32 MB fold and ee_game_ram_end are the original's.
// orig: (host) the RAM's usable size: 64 MB, or the session's
u32 ee_ram_size();
// orig: (host) a second memory aside (a room's own pause menu, src/game/net/room_menu.h): ee_ram_aside_take copies the RAM and
// the scratchpad into it, ee_ram_aside_swap puts it in the RAM's place (and again: back), every access then its own. At a
// game frame's boundary only, with nothing reading the memory beside (the pipelined frame drawn, the game thread idle). False,
// and nothing done, while a journal is on or when the RAM's size changed since the copy. ee_ram_aside_base: the one not in place
bool ee_ram_aside_take();
bool ee_ram_aside_swap();
const u8* ee_ram_aside_base();
// orig: (host) the most a session's RAM may be: 256 MB (<PREFIX>SESSION_RAM_MB, testing: a power of two from 64 to 512)
u32 ee_session_ram_max();
// orig: (host) the RAM grown to `bytes` (a power of two, 64 MB to ee_session_ram_max: the part above 64 MB zero), or with
// 0 back to the original's 64 MB (what was above dropped: zeros when grown again). Not while a journal is on; false when
// refused
bool ee_session_memory(u32 bytes);
// orig: (host) classes of the game in the host's areas above 32 MB (the extra players' items in hand,
// host_layout::MULTIHERO_ITEMS): ee_game_ram_end and the DMA addresses' mask reach the whole 64 MB while on
void ee_host_area_classes(bool on);
// orig: (host) the end of the game's memory for the host's sanity checks of the game's pointers (a class's packets, a
// moby walk, a DMA source): the PS2's 32 MB, or the session's whole RAM while a session's memory is on
RAC_PS2_HOT_INLINE u32 ee_game_ram_end() { return ee_detail::g_game_end; }
// orig: (host) the mask of a DMA tag's address as the chain walkers read it (the 32 MB the PS2's DMA reaches, quadword
// aligned; a session's whole RAM while its memory is on: its classes' packets above 64 MB)
RAC_PS2_HOT_INLINE u32 ee_dma_addr_mask() { return ee_detail::g_mirror_mask & ~0xfu; }
// orig: (host) the RAM offset a kseg0 / kseg1 / uncached-mirror address reads (the 32 MB fold, or the session's RAM),
// 0xffffffff for none (hardware registers)
u32 ee_mirror_phys(u32 vaddr);
#endif
// (`journal` false: an access that only reads, not saved by a journal; `size` != 0: an access of that many bytes, else one
// through a pointer that may run on into the next page)
void* ee_ram_ptr_slow(u32 vaddr, bool journal = true, u32 size = 0);
#if defined(RAC_PS2_EE_DIRECT_BASE) && RAC_PS2_EE_DIRECT_BASE
// ---- The direct form (RAC_KNOB_EE_DIRECT_BASE) ----
// For a console whose address space the game's port can lay out: the RAM at RAC_PS2_EE_DIRECT_BASE and the scratchpad at SPR_BASE + that,
// both the port's (ee_direct_ram, ee_direct_spr below). The PS2's address a is the host's a + RAC_PS2_EE_DIRECT_BASE and nothing is
// tested: the sum is made once for an object, its fields are the load's and the store's own displacements.
// - Address 0 is RAM, as on the EE: g_ee_null_is_ram is not asked.
// - An address that is no memory is the processor's fault, for the port's handler: a mirror's access done on the RAM it folds to
//   (ee_mirror_phys), any other reads 0 and writes nothing (g_ee_oob_is_zero's way). Nothing thrown.
// - A constant address outside the RAM and the scratchpad (a hardware register's) takes ee_ram_ptr_slow, its rules as they are: decided
//   when compiled, no code at any other access.
// - No write is seen. A journal keeps only what it is told of before it is written: ee_journal_note. The frame layer (ee_journal.h), which
//   nobody could tell, does not start. The bridge guard sees the slow path's accesses alone.
#if !(defined(RAC_PS2_EE_SESSION) && RAC_PS2_EE_SESSION) || !(defined(RAC_PS2_EE_WORDS_BE) && RAC_PS2_EE_WORDS_BE)
#error "rac-engine: RAC_KNOB_EE_DIRECT_BASE needs RAC_KNOB_EE_SESSION 1 and RAC_KNOB_EE_WORDS_BE 1 (src/rac/ps2/CMakeLists.txt)"
#endif
#define RAC_PS2_EE_DIRECT 1
#define RAC_PS2_DIRECT_INLINE [[gnu::always_inline]] inline
// orig: (host) the game's port's: `bytes` of memory, whatever they hold, at RAC_PS2_EE_DIRECT_BASE (the RAM, as large as a session may grow
// it, and EE_SLACK) and at SPR_BASE + RAC_PS2_EE_DIRECT_BASE (the scratchpad and EE_SLACK), there until the program ends; nullptr when
// they cannot be had
u8* ee_direct_ram(size_t bytes);
u8* ee_direct_spr(size_t bytes);
// Where the access of an address outside them goes, for the port's handler of the processor's faults: the host's place of the RAM it is a
// mirror of, nullptr when it is none's (a read gives 0, a write is lost). Fit for such a handler: nothing printed, allocated or thrown
u8* ee_direct_fold(u32 vaddr);
namespace ee_detail {
RAC_PS2_DIRECT_INLINE constexpr bool direct_memory(u32 a) { return a < 0x10000000u || a - SPR_BASE < static_cast<u32>(SPR_SIZE); }
// the host's place of the PS2's address a, `swizzle` the byte's or halfword's within its word (after the sum: an object's own is then
// made once for its bytes too)
RAC_PS2_DIRECT_INLINE u8* direct(u32 a, u32 swizzle = 0) {
    constexpr u32 base = static_cast<u32>(RAC_PS2_EE_DIRECT_BASE);
#if defined(_ARCH_PPC) && defined(__OPTIMIZE__)
    // (a constant address: its high half in a register, the low one the access's displacement - the compiler alone makes the whole
    // address in two instructions for every access)
    if (__builtin_constant_p(a)) {
        const u32 host = (a + base) ^ swizzle;
        u32 high;
        asm("lis %0,%1" : "=b"(high) : "n"(static_cast<int>(static_cast<int16_t>((host + 0x8000u) >> 16))));
        return reinterpret_cast<u8*>(high) + static_cast<int16_t>(host & 0xffffu);
    }
#endif
    return reinterpret_cast<u8*>((a + base) ^ swizzle);
}
}  // namespace ee_detail
RAC_PS2_DIRECT_INLINE void* ee_ram_ptr(u32 vaddr) {
    if (__builtin_constant_p(vaddr) && !ee_detail::direct_memory(vaddr)) return ee_ram_ptr_slow(vaddr);
    return ee_detail::direct(vaddr);
}
RAC_PS2_DIRECT_INLINE void* ee_ram_ptr_write(u32 vaddr, u32 size, u32 swizzle = 0) {
    if (__builtin_constant_p(vaddr) && !ee_detail::direct_memory(vaddr)) return ee_ram_ptr_slow(vaddr ^ swizzle, true, size);
    return ee_detail::direct(vaddr, swizzle);
}
RAC_PS2_DIRECT_INLINE const void* ee_ram_ptr_read(u32 vaddr, u32 swizzle = 0) {
    if (__builtin_constant_p(vaddr) && !ee_detail::direct_memory(vaddr)) return ee_ram_ptr_slow(vaddr ^ swizzle, false);
    return ee_detail::direct(vaddr, swizzle);
}
#else
RAC_PS2_HOT_INLINE void* ee_ram_ptr(u32 vaddr) {
    if (vaddr - 1u < ee_detail::g_fast_last) return ee_detail::g_ram + vaddr;  // (1 .. 64 MB - 1)
    if (vaddr - SPR_BASE < static_cast<u32>(SPR_SIZE) && RAC_PS2_SPR_INLINE != nullptr) return RAC_PS2_SPR_INLINE + (vaddr - SPR_BASE);
    if (ee_detail::g_jseen != nullptr && vaddr - 1u < ee_detail::g_read_last) {  // (a journal on: its page and the next saved already)
        const u32 p = vaddr >> 12;
        if ((ee_detail::g_jseen[p] & ee_detail::g_jseen[p + 1]) != 0) return ee_detail::g_ram + vaddr;
    }
    return ee_ram_ptr_slow(vaddr);
}
// A pointer for a write of `size` bytes (ee_write): the journal saves the pages those bytes are on
RAC_PS2_HOT_INLINE void* ee_ram_ptr_write(u32 vaddr, u32 size) {
    if (vaddr - 1u < ee_detail::g_fast_last) return ee_detail::g_ram + vaddr;
    if (vaddr - SPR_BASE < static_cast<u32>(SPR_SIZE) && RAC_PS2_SPR_INLINE != nullptr) return RAC_PS2_SPR_INLINE + (vaddr - SPR_BASE);
    if (ee_detail::g_jseen != nullptr && vaddr - 1u < ee_detail::g_read_last) {
        if ((ee_detail::g_jseen[vaddr >> 12] & ee_detail::g_jseen[(vaddr + size - 1) >> 12]) != 0) return ee_detail::g_ram + vaddr;
    }
    return ee_ram_ptr_slow(vaddr, true, size);
}
// A pointer for a read only (ee_read): the same as ee_ram_ptr, but the journal does not save the page (reads
// change nothing to put back).
RAC_PS2_HOT_INLINE const void* ee_ram_ptr_read(u32 vaddr) {
    if (vaddr - 1u < ee_detail::g_read_last) return ee_detail::g_ram + vaddr;
    if (vaddr - SPR_BASE < static_cast<u32>(SPR_SIZE) && RAC_PS2_SPR_INLINE != nullptr) return RAC_PS2_SPR_INLINE + (vaddr - SPR_BASE);
    return ee_ram_ptr_slow(vaddr, false);
}
#endif
const void* ee_ram_ptr_const(u32 vaddr);  // (rac3's)
// A pointer to `n` bytes in one piece, for the copies below when they are longer than EE_SLACK: throws when they run past the
// end of the RAM or the scratchpad they start in. `write`: the journal saves every page of them
void* ee_ram_ptr_range(u32 vaddr, size_t n, bool write);

// On the EE address 0 is ordinary (kernel) memory: the original code reads it through null class
// slots and the like. The host treats 0 as a null pointer unless this is set (rac1: <PREFIX>REAL_HERO).
extern bool g_ee_null_is_ram;
// oracle tests only: an unmapped address resolves to a zeroed scratch (a read gives 0, a write is lost), as in the EE interpreter
extern bool g_ee_oob_is_zero;

// A journal of EE memory (the host runs ported code a second time for the renderer and puts the memory back): from
// begin, every RAM page reached through ee_ram_ptr is saved at its first access, the scratchpad whole; restore writes them all
// back (returns the number of pages). Pointers taken before begin (ee_get_ram_base ...) are not journaled: the code run in
// between must reach memory only through ee_ram_ptr (ee_read / ee_write and the views built on it). Single-threaded, not nested.
void ee_journal_begin();
size_t ee_journal_restore();
bool ee_journal_active();
// A host-only range of RAM (at or above the game's 32 MB) the journal does not save nor put back: what a run inside the journal
// writes there stays after restore (the renderer's shadow runs' scratch chains, mrp_lod.cpp). Page-aligned; empty: none.
#if defined(RAC_PS2_EE_SESSION) && RAC_PS2_EE_SESSION
void ee_journal_unsaved(u32 lo, u32 hi);
#endif
// What a journal's code is about to write, [vaddr, vaddr + size) of the RAM or of the scratchpad, told before it writes: the direct form's
// journal sees no access and keeps these bytes alone (nothing while no journal is on; a range told twice is kept once). With every other
// form the accessors do it: nothing. ee_journal_note_all: the whole RAM and the scratchpad, for a test's code whose writes nobody can list
// (a copy of all of it: slow). (testing, the direct form: <PREFIX>WIIU_JCHECK=1, ee_memory.cpp, finds a write nobody told of)
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
void ee_journal_note(u32 vaddr, u32 size);
void ee_journal_note_all();
#else
inline void ee_journal_note(u32, u32) {}
inline void ee_journal_note_all() {}
#endif

// Debugging: with EE_BT set, prints a backtrace (where a bad EE address came from). Always keeps it (cheap: return
// addresses only) for ee_debug_backtrace_print_kept, which the EE thread prints when such an error leaves the game's thread;
// the serial counts the kept ones (one more per bad address)
void ee_debug_backtrace();
unsigned long long ee_debug_backtrace_serial();
void ee_debug_backtrace_print_kept(const char* why);

// Check if a virtual address range is valid.
bool ee_is_valid_addr(u32 vaddr, u32 size);

// ---- The byte order of EE memory (RAM, scratchpad) ----
// Host-native 32-bit words. On a little-endian host (every PC) that is the PS2's own layout, byte for byte, and every helper
// here is the plain access (inline: nothing compiled until used). On a big-endian host (RAC_PS2_EE_WORDS_BE: the Wii U) a word,
// a float and a record of them read and written in place are right as they are; the byte of the PS2's address a lives at
// a ^ 3, a halfword at a ^ 2, and a doubleword's low word comes first (at a) as on the PS2. Code that reaches EE memory through
// bytes (a byte or halfword pointer, a memcpy not of whole words, a file's bytes) goes through these, so one source serves
// both hosts; ee_read / ee_write do it themselves. (rac1 port/wiiu's runtime/kernel/ee_memory.h)
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__ && !(defined(RAC_PS2_EE_WORDS_BE) && RAC_PS2_EE_WORDS_BE)
#error "rac-engine: a big-endian host needs RAC_KNOB_EE_WORDS_BE 1 (src/rac/ps2/CMakeLists.txt)"
#endif
#if defined(RAC_PS2_EE_WORDS_BE) && RAC_PS2_EE_WORDS_BE
inline constexpr u32 EE_BYTE_SWIZZLE = 3u;  // a byte's host offset: a ^ 3
inline constexpr u32 EE_HALF_SWIZZLE = 2u;  // a halfword's: a ^ 2
#else
inline constexpr u32 EE_BYTE_SWIZZLE = 0u;
inline constexpr u32 EE_HALF_SWIZZLE = 0u;
#endif
inline constexpr u32 ee_byte_addr(u32 a) { return a ^ EE_BYTE_SWIZZLE; }
inline constexpr u32 ee_half_addr(u32 a) { return a ^ EE_HALF_SWIZZLE; }

// A record read or written whole with ee_read / ee_write (more than eight bytes). On a big-endian host:
// - made of 32-bit fields alone (u32, s32, float: a quadword of floats, a VU vector), it is laid out like EE memory: declare
//   it RAC_PS2_EE_WORDS_ONLY and it is copied as it is;
// - any other record is copied as the PS2's bytes and its fields put in the host's order by the game's le_fix(T&), found by
//   ADL (the one its files' parsers use). A record with neither does not compile there.
// On a little-endian host both are a plain copy.
template <typename T>
struct ee_words_only : std::false_type {};
#define RAC_PS2_EE_WORDS_ONLY(T) \
    template <>                  \
    struct ee_words_only<T> : std::true_type {}

// A quadword copied between two places of EE memory as it is (the same layout at both ends)
struct alignas(8) EeQuad {
    u32 w[4];
};
RAC_PS2_EE_WORDS_ONLY(EeQuad);

namespace ee_detail {
// the host address of the access: a byte's or a halfword's moved within its word
template <typename T>
inline constexpr u32 swizzle(u32 vaddr) {
    if constexpr (sizeof(T) == 1) return ee_byte_addr(vaddr);
    else if constexpr (sizeof(T) == 2) return ee_half_addr(vaddr);
    else return vaddr;
}
template <typename T>
inline constexpr u32 swizzle_of = sizeof(T) == 1 ? EE_BYTE_SWIZZLE : sizeof(T) == 2 ? EE_HALF_SWIZZLE : 0u;
}  // namespace ee_detail

// A reference to a scalar of EE memory (a counter a ported routine updates in place): a byte's or a halfword's host place is
// its swizzled address, a word's its own. Not for arrays: a pointer to bytes or halfwords cannot be indexed on a big-endian host.
template <typename T>
inline T& ee_ref(u32 vaddr) {
    static_assert(sizeof(T) <= 4, "a scalar of at most a word");
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
    return *static_cast<T*>(ee_ram_ptr_write(vaddr, static_cast<u32>(sizeof(T)), ee_detail::swizzle_of<T>));
#else
    return *static_cast<T*>(ee_ram_ptr(ee_detail::swizzle<T>(vaddr)));
#endif
}

#if defined(RAC_PS2_EE_WORDS_BE) && RAC_PS2_EE_WORDS_BE
// Bytes in the PS2's order (a file's, a disc sector's, a DMA packet's) to / from EE memory at vaddr: each byte at its
// swizzled place (whole words reversed at once)
void ee_copy_in(u32 vaddr, const void* src, size_t n);
void ee_copy_out(void* dst, u32 vaddr, size_t n);
// The same on a host buffer laid out as EE memory (the RAM or scratchpad block, a copy of it): `base` is address 0 of that
// layout's words (4-byte aligned)
void ee_bytes_to_words(u8* base, size_t off, const void* src, size_t n);
void ee_words_to_bytes(void* dst, const u8* base, size_t off, size_t n);
// n bytes of EE memory set to zero (whole words in place, the edges' bytes at their swizzled places)
void ee_zero(u32 vaddr, size_t n);
// n bytes of EE memory at vaddr in the PS2's order, for code that reads them as bytes: a copy in `tmp` (valid while `tmp`
// lives and is not changed)
const u8* ee_bytes_view(u32 vaddr, size_t n, std::vector<u8>& tmp);
#else
// (a little-endian host: the plain copies, inline)
inline void ee_copy_in(u32 vaddr, const void* src, size_t n) {
    if (n == 0) return;
    void* p = n <= EE_SLACK ? ee_ram_ptr_write(vaddr, static_cast<u32>(n)) : ee_ram_ptr_range(vaddr, n, true);
    if (p == nullptr) throw std::runtime_error("Attempted write to null pointer");
    std::memcpy(p, src, n);
}
inline void ee_copy_out(void* dst, u32 vaddr, size_t n) {
    if (n == 0) return;
    const void* p = n <= EE_SLACK ? ee_ram_ptr_read(vaddr) : ee_ram_ptr_range(vaddr, n, false);
    if (p == nullptr) throw std::runtime_error("Attempted read from null pointer");
    std::memcpy(dst, p, n);
}
inline void ee_bytes_to_words(u8* base, size_t off, const void* src, size_t n) { std::memcpy(base + off, src, n); }
inline void ee_words_to_bytes(void* dst, const u8* base, size_t off, size_t n) { std::memcpy(dst, base + off, n); }
inline void ee_zero(u32 vaddr, size_t n) {
    if (n == 0) return;
    void* p = n <= EE_SLACK ? ee_ram_ptr_write(vaddr, static_cast<u32>(n)) : ee_ram_ptr_range(vaddr, n, true);
    if (p == nullptr) throw std::runtime_error("Attempted write to null pointer");
    std::memset(p, 0, n);
}
inline const u8* ee_bytes_view(u32 vaddr, size_t, std::vector<u8>&) { return static_cast<const u8*>(ee_ram_ptr(vaddr)); }
#endif

#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
// (the direct form: the swizzling form's values, each access in place and inline. A scalar and a record of words are read as their own
// type, any aliasing allowed: a float straight into its register, a record's fields each on its own)
template <typename T>
RAC_PS2_DIRECT_INLINE T ee_read(u32 vaddr) {
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
    if constexpr (sizeof(T) == 8) {  // (the low word at the lower address)
        typedef u32 Word __attribute__((may_alias));
        const Word* const w = static_cast<const Word*>(ee_ram_ptr_read(vaddr));
        const uint64_t v = (static_cast<uint64_t>(w[1]) << 32) | w[0];
        if constexpr (std::is_integral_v<T>) {
            return static_cast<T>(v);
        } else {
            T val;
            std::memcpy(&val, &v, 8);
            return val;
        }
    } else if constexpr (sizeof(T) > 4 && !ee_words_only<T>::value) {
        T val;
        ee_copy_out(&val, vaddr, sizeof(T));
        le_fix(val);
        return val;
    } else if constexpr (sizeof(T) > 4) {
        typedef T Record __attribute__((may_alias, aligned(4)));
        return *static_cast<const Record*>(ee_ram_ptr_read(vaddr));
    } else if constexpr (std::is_scalar_v<T>) {
        typedef T Scalar __attribute__((may_alias));
        return *static_cast<const Scalar*>(ee_ram_ptr_read(vaddr, ee_detail::swizzle_of<T>));
    } else {
        T val;
        std::memcpy(&val, ee_ram_ptr_read(vaddr, ee_detail::swizzle_of<T>), sizeof(T));
        return val;
    }
}
template <typename T>
RAC_PS2_DIRECT_INLINE void ee_write(u32 vaddr, const T& val) {
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
    if constexpr (sizeof(T) == 8) {
        uint64_t v;
        if constexpr (std::is_integral_v<T>) v = static_cast<uint64_t>(val);
        else std::memcpy(&v, &val, 8);
        typedef u32 Word __attribute__((may_alias));
        Word* const w = static_cast<Word*>(ee_ram_ptr_write(vaddr, 8));
        w[0] = static_cast<u32>(v);
        w[1] = static_cast<u32>(v >> 32);
    } else if constexpr (sizeof(T) > 4 && !ee_words_only<T>::value) {
        T le = val;
        le_fix(le);  // (the same swap both ways)
        ee_copy_in(vaddr, &le, sizeof(T));
    } else if constexpr (sizeof(T) > 4) {
        typedef T Record __attribute__((may_alias, aligned(4)));
        *static_cast<Record*>(ee_ram_ptr_write(vaddr, static_cast<u32>(sizeof(T)))) = val;
    } else if constexpr (std::is_scalar_v<T>) {
        typedef T Scalar __attribute__((may_alias));
        *static_cast<Scalar*>(ee_ram_ptr_write(vaddr, static_cast<u32>(sizeof(T)), ee_detail::swizzle_of<T>)) = val;
    } else {
        std::memcpy(ee_ram_ptr_write(vaddr, static_cast<u32>(sizeof(T)), ee_detail::swizzle_of<T>), &val, sizeof(T));
    }
}
// A quadword from one place of EE memory to another (lq / sq: both eight-byte aligned), as two doublewords through the FPU's registers
RAC_PS2_DIRECT_INLINE void ee_quad_copy(u32 dst, u32 src) {
    typedef double Pair __attribute__((may_alias));
    const Pair* const s = static_cast<const Pair*>(ee_ram_ptr_read(src));
    const double lo = s[0], hi = s[1];
    Pair* const d = static_cast<Pair*>(ee_ram_ptr_write(dst, 16));
    d[0] = lo;
    d[1] = hi;
}
#elif defined(RAC_PS2_EE_WORDS_BE) && RAC_PS2_EE_WORDS_BE
// (a big-endian host, whatever RAC_PS2_EE_ACCESSORS says: rac1 port/wiiu's swizzling forms)
template <typename T>
T ee_read(u32 vaddr) {
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
    const void* ptr = ee_ram_ptr_read(ee_detail::swizzle<T>(vaddr));
    if (!ptr) {
        ee_debug_backtrace();
        throw std::runtime_error("Attempted read from null pointer");
    }
    T val;
    if constexpr (sizeof(T) == 8) {  // (the low word at the lower address)
        u32 w[2];
        std::memcpy(w, ptr, 8);
        const uint64_t v = (static_cast<uint64_t>(w[1]) << 32) | w[0];
        std::memcpy(&val, &v, 8);
        return val;
    } else if constexpr (sizeof(T) > 4 && !ee_words_only<T>::value) {
        ee_copy_out(&val, vaddr, sizeof(T));
        le_fix(val);
        return val;
    }
    std::memcpy(&val, ptr, sizeof(T));
    return val;
}
template <typename T>
void ee_write(u32 vaddr, const T& val) {
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
    void* ptr = ee_ram_ptr_write(ee_detail::swizzle<T>(vaddr), static_cast<u32>(sizeof(T)));
    if (!ptr) {
        throw std::runtime_error("Attempted write to null pointer");
    }
    if constexpr (sizeof(T) == 8) {
        uint64_t v;
        std::memcpy(&v, &val, 8);
        const u32 w[2] = {static_cast<u32>(v), static_cast<u32>(v >> 32)};
        std::memcpy(ptr, w, 8);
        return;
    } else if constexpr (sizeof(T) > 4 && !ee_words_only<T>::value) {
        T le = val;
        le_fix(le);  // (the same swap both ways)
        ee_copy_in(vaddr, &le, sizeof(T));
        return;
    }
    std::memcpy(ptr, &val, sizeof(T));
}
#elif defined(RAC_PS2_EE_ACCESSORS) && RAC_PS2_EE_ACCESSORS == 2
// (the null address's error, out of line and cold: the accessors' inline part is the pointer and the copy)
[[noreturn, gnu::cold, gnu::noinline]] void ee_read_null();
[[noreturn, gnu::cold, gnu::noinline]] void ee_write_null();

// Safe templated memory read.
template <typename T>
RAC_PS2_HOT_INLINE T ee_read(u32 vaddr) {
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
    const void* ptr = ee_ram_ptr_read(vaddr);
    if (__builtin_expect(ptr == nullptr, 0)) ee_read_null();
    T val;
    std::memcpy(&val, ptr, sizeof(T));
    return val;
}

// Safe templated memory write.
template <typename T>
RAC_PS2_HOT_INLINE void ee_write(u32 vaddr, const T& val) {
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
    void* ptr = ee_ram_ptr_write(vaddr, static_cast<u32>(sizeof(T)));
    if (__builtin_expect(ptr == nullptr, 0)) ee_write_null();
    std::memcpy(ptr, &val, sizeof(T));
}
#elif defined(RAC_PS2_EE_ACCESSORS) && RAC_PS2_EE_ACCESSORS == 1
// (RAC_PS2_EE_ACCESSORS 1: the accessors declared inline - not forced: the compiler decides per call site - and their error for a
// null address out of line and cold, so that their body is the pointer and the copy; rac1's docs/performance.md)
[[noreturn, gnu::cold, gnu::noinline]] void ee_read_null();
[[noreturn, gnu::cold, gnu::noinline]] void ee_write_null();
template <typename T>
inline T ee_read(u32 vaddr) {
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
    const void* ptr = ee_ram_ptr_read(vaddr);
    if (__builtin_expect(ptr == nullptr, 0)) ee_read_null();
    T val;
    std::memcpy(&val, ptr, sizeof(T));
    return val;
}
template <typename T>
inline void ee_write(u32 vaddr, const T& val) {
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
    void* ptr = ee_ram_ptr_write(vaddr, static_cast<u32>(sizeof(T)));
    if (__builtin_expect(ptr == nullptr, 0)) ee_write_null();
    std::memcpy(ptr, &val, sizeof(T));
}
#else
// Safe templated memory read.
template <typename T>
T ee_read(u32 vaddr) {
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
    const void* ptr = ee_ram_ptr_read(vaddr);
    if (!ptr) {
        ee_debug_backtrace();
        throw std::runtime_error("Attempted read from null pointer");
    }
    T val;
    std::memcpy(&val, ptr, sizeof(T));
    return val;
}

// Safe templated memory write.
template <typename T>
void ee_write(u32 vaddr, const T& val) {
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
    void* ptr = ee_ram_ptr_write(vaddr, static_cast<u32>(sizeof(T)));
    if (!ptr) {
        throw std::runtime_error("Attempted write to null pointer");
    }
    std::memcpy(ptr, &val, sizeof(T));
}
#endif

// Get the base pointer of the RAM block (rac3: 32 MB; rac1: 64 MB, the PS2's 32 MB and the host area above them, a session's
// ee_ram_size) (useful for debug inspectors/tools).
u8* ee_get_ram_base();

// Get the base pointer of the 16KB Scratchpad block.
u8* ee_get_scratchpad_base();

} // namespace RAC_PS2_NS
