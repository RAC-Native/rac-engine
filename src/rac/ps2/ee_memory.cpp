// rac/ps2/ee_memory.cpp — the EE's memory (ee_memory.h), the journal (ee_journal.h), the bridge guard's hand-off and the read
// watch (stage A5, docs/a5.md). For now two whole definitions, as each game had them, chosen by ee_memory.h's RAC_PS2_EE_SESSION:
//   1  rac1's (9ac87129): the RAM one reserved block a custom-level session grows, the bridge guard rac::verify's (the game's
//      bridge_guard_init), the journal's unsaved range
//   0  rac3's (56bb808): the RAM a vector, the bridge guard installed (ee_guard.h), the read / write watch and the access map
//      (ee_read_watch.h), the journal's known and skipped pages
// Their convergence (one RAM, one guard hand-off, the watch and the journal's ranges for every game) changes what a game runs and
// waits for each game's gate (docs/a5.md). The game defines disc_boot_elf_path (its disc's boot ELF).
#include <rac/ps2/ee_memory.h>
#include <rac/ps2/ee_journal.h>
#include <rac/core/env.h>
#include <rac/platform/platform.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <vector>
#include <stdexcept>
#include <string>
#include <atomic>
#include <thread>
#include <fstream>
#include <iostream>
#if defined(RAC_PS2_EE_SESSION) && RAC_PS2_EE_SESSION
#include <rac/verify/guard.h>
#else
#include <rac/ps2/ee_guard.h>
#include <rac/ps2/ee_read_watch.h>
#include <map>
#if !defined(_WIN32)
#include <dlfcn.h>
#if !defined(__ANDROID__)
#include <execinfo.h>
#endif
#endif
#endif

namespace RAC_PS2_NS {

namespace {
// the place of this thread's last bad EE address (ee_debug_backtrace, before each throw), kept for ee_debug_backtrace_print_kept:
// the error reaches the host only after the EE thread's coroutine has rethrown it, its own place gone by then
struct KeptTrace {
    void* frames[32];
    int count = 0;
    unsigned long long serial = 0;
};
thread_local KeptTrace t_kept;
}  // namespace

// orig: (host) the game's: the path of its disc's boot ELF (the first PT_LOAD is the EE's memory at start)
std::string disc_boot_elf_path();

namespace {
// (the boot ELF's little-endian header fields on the host; on a little-endian host as they are)
[[maybe_unused]] inline u32 elf_le32(u32 v) {
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    return __builtin_bswap32(v);
#else
    return v;
#endif
}
}  // namespace

#if defined(RAC_PS2_EE_SESSION) && RAC_PS2_EE_SESSION
// ---- rac1's ----
// orig: (host) the game's: <PREFIX>BRIDGE_GUARD read, rac::verify's guard set up; true when it is on
bool bridge_guard_init();

#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
// (the direct form: the scratchpad and the RAM at their fixed places, the game's port's memory - ee_direct_spr, ee_direct_ram)
namespace {
struct FixedSpr {
    static constexpr size_t kBytes = 16 * 1024 + EE_SLACK;
    u8* at = nullptr;
    bool empty() const { return at == nullptr; }
    u8* data() const { return at; }
    size_t size() const { return empty() ? 0 : kBytes; }
    u8* begin() const { return at; }
    u8* end() const { return at + size(); }
};
}  // namespace
static FixedSpr g_scratchpad_buffer;
#else
static std::vector<u8> g_scratchpad_buffer;
#endif

// The RAM: one reserved block, as large as a custom-level session may grow it (ee_session_ram_max), of which the first
// g_ram_size bytes are usable: 64 MB (the PS2's 32 MB and the host's areas above them, rac1's runtime/level/host_layout.h), more
// while a session's memory is on (ee_session_memory). Its pages cost memory only once touched (::rac::platform::memory_reserve).
constexpr u32 RAM_BASE_SIZE = 64 * 1024 * 1024;  // 64MB
static u8* g_ram_block = nullptr;
static size_t g_ram_reserved = 0;
static u32 RAM_SIZE = 0;  // (the usable size: 0 before init_memory)
constexpr u32 SCRATCHPAD_SIZE = 16 * 1024;  // 16KB
constexpr u32 SCRATCHPAD_START = 0x70000000;
constexpr u32 SCRATCHPAD_END = 0x70004000;

namespace ee_detail {
u8* g_ram = nullptr;
u8* g_spr = nullptr;
u8* g_spr_fast = nullptr;
u32 g_fast_last = 0;
u32 g_read_last = 0;
const u8* g_jseen = nullptr;
u32 g_game_end = 0x02000000u;
u32 g_mirror_mask = 0x01FFFFFFu;
}  // namespace ee_detail
#if defined(RAC_PS2_EE_ACCESSORS) && RAC_PS2_EE_ACCESSORS != 0
// (ee_read / ee_write's error for a null address: the same as their inline code without the switch)
void ee_read_null() {
    ee_debug_backtrace();
    throw std::runtime_error("Attempted read from null pointer");
}
void ee_write_null() { throw std::runtime_error("Attempted write to null pointer"); }
#endif
namespace {
// Why the inline paths are off, the one owner of that switch: a journal on (the writes: each page saved at its first access) and
// the bridge guard on (every access: each one tested against the guarded ranges, rac/verify/guard.h). The guard is set once,
// by init_memory, before the host's other threads start; a journal turns its bit on and off around a shadow run.
constexpr unsigned FAST_OFF_JOURNAL = 1u, FAST_OFF_GUARD = 2u;
unsigned g_fast_off = 0;
bool g_host_classes = false;  // (ee_host_area_classes)
bool g_guard_on = false;  // (the slow path's one test: the bridge guard is on)
// the inline path's view of the buffers, after each change of them. (Each word written only when it changes: a journal's begin and
// end change g_fast_last alone, on the game's thread, while the host's other threads - the drawing beside the game thread, the
// scene's worker - read memory through the others; ee_copy.h)
void fast_path_update() {
    auto set = [](auto& word, auto value) {
        if (word != value) word = value;
    };
    u8* const spr = g_scratchpad_buffer.empty() ? nullptr : g_scratchpad_buffer.data();
    const bool guard = (g_fast_off & FAST_OFF_GUARD) != 0;
    set(ee_detail::g_ram, RAM_SIZE == 0 ? nullptr : g_ram_block);
    set(ee_detail::g_spr, spr);
    set(ee_detail::g_spr_fast, guard ? nullptr : spr);
    set(ee_detail::g_fast_last, RAM_SIZE == 0 || g_fast_off != 0 ? 0u : RAM_SIZE - 1u);
    set(ee_detail::g_read_last, RAM_SIZE == 0 || guard ? 0u : RAM_SIZE - 1u);
    const bool session = RAM_SIZE > RAM_BASE_SIZE;
    set(ee_detail::g_game_end, session ? RAM_SIZE : g_host_classes ? RAM_BASE_SIZE : 0x02000000u);
    set(ee_detail::g_mirror_mask, session ? RAM_SIZE - 1u : g_host_classes ? RAM_BASE_SIZE - 1u : 0x01FFFFFFu);
}
// `why`'s reason for the inline paths to be off set or cleared
[[maybe_unused]] void fast_path_off(unsigned why, bool off) {
    g_fast_off = off ? g_fast_off | why : g_fast_off & ~why;
    fast_path_update();
}
// an access the slow path resolved, to the bridge guard (while it is on): `journal` false is a read (ee_ram_ptr_read), a size a
// write (ee_ram_ptr_write), neither a pointer (ee_ram_ptr: V(), M(), a buffer)
inline void guard_access(u32 addr, bool journal, u32 size, const void* caller, const void* cfa) {
    ::rac::verify::guard_access(addr, size, !journal ? ::rac::verify::GuardAccess::Read : size != 0 ? ::rac::verify::GuardAccess::Write
                                                                                    : ::rac::verify::GuardAccess::Pointer,
                                caller, cfa);
}
}  // namespace

// orig: (host) see ee_memory.h
u32 ee_session_ram_max() {
    static const u32 max = [] {
        // (testing: <PREFIX>SESSION_RAM_MB, a power of two from 64 to 512; 256 MB otherwise)
        u32 mb = 256;
        if (const char* e = std::getenv(RAC_ENV("SESSION_RAM_MB")); e != nullptr && *e != 0) mb = static_cast<u32>(std::atoi(e));
        if (mb < 64 || mb > 512 || (mb & (mb - 1)) != 0) {
            std::fprintf(stderr, "[EE Memory] " RAC_ENV("SESSION_RAM_MB") "=%u is not a power of two from 64 to 512: 256 used\n", mb);
            mb = 256;
        }
        return mb << 20;
    }();
    return max;
}

// orig: (host) see ee_memory.h
u32 ee_ram_size() { return RAM_SIZE; }
void ee_host_area_classes(bool on) {
    g_host_classes = on;
    fast_path_update();
}

void init_memory() {
    if (RAM_SIZE == 0) {
        g_ram_reserved = ee_session_ram_max();
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
        g_ram_block = ee_direct_ram(g_ram_reserved + EE_SLACK);
        if (g_ram_block != ee_detail::direct(0) || !::rac::platform::memory_commit(g_ram_block, RAM_BASE_SIZE + EE_SLACK)) {
            g_ram_block = nullptr;
            throw std::runtime_error("EE memory: its fixed place could not be had");
        }
        std::memset(g_ram_block, 0, RAM_BASE_SIZE + EE_SLACK);  // (the rest when a session's memory is on: ee_session_memory)
#else
        g_ram_block = static_cast<u8*>(::rac::platform::memory_reserve(g_ram_reserved + EE_SLACK));
        if (g_ram_block == nullptr || !::rac::platform::memory_commit(g_ram_block, RAM_BASE_SIZE + EE_SLACK))
            throw std::runtime_error("EE memory: the address space could not be reserved");
#endif
        RAM_SIZE = RAM_BASE_SIZE;
        
        // Load the base ELF PT_LOAD segment if available
        // the disc's own boot ELF (SCUS_971.99, or the PAL disc's SCES_509.16), its PT_LOAD as its program
        // header gives it (SCUS_971.99: offset 0x1000, 0x13d2e0 bytes at 0x100080)
        const std::string elf_path = disc_boot_elf_path();
        std::ifstream file(elf_path, std::ios::binary);
        if (file.is_open()) {
            u32 ph[8] = {};
            u32 phoff = 0;
            file.seekg(0x1c, std::ios::beg);
            file.read(reinterpret_cast<char*>(&phoff), 4);
#if defined(RAC_PS2_EE_WORDS_BE) && RAC_PS2_EE_WORDS_BE
            phoff = elf_le32(phoff);
#endif
            file.seekg(phoff, std::ios::beg);
            file.read(reinterpret_cast<char*>(ph), sizeof ph);
#if defined(RAC_PS2_EE_WORDS_BE) && RAC_PS2_EE_WORDS_BE
            for (u32& f : ph) f = elf_le32(f);
#endif
            file.seekg(ph[1], std::ios::beg);
            const u32 segment_vaddr = ph[2];
            const u32 segment_size = ph[4];
            if (segment_vaddr <= RAM_SIZE && segment_size <= RAM_SIZE - segment_vaddr) {  // (no sum that wraps: a damaged file)
#if defined(RAC_PS2_EE_WORDS_BE) && RAC_PS2_EE_WORDS_BE
                std::vector<char> seg(segment_size);
                file.read(seg.data(), segment_size);
                ee_bytes_to_words(g_ram_block, segment_vaddr, seg.data(), segment_size);
#else
                file.read(reinterpret_cast<char*>(g_ram_block + segment_vaddr), segment_size);
#endif
                std::cout << "[EE Memory] Loaded base ELF segment (size: " << segment_size << " bytes) to 0x" << std::hex << segment_vaddr << std::dec << std::endl;
            }
        } else if (!elf_path.empty()) {  // (empty: the game loads its ELF itself)
            std::cerr << "[EE Memory] WARNING: Could not open base ELF dump: " << elf_path << std::endl;
        }
    }
    if (g_scratchpad_buffer.empty()) {
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
        g_scratchpad_buffer.at = ee_direct_spr(FixedSpr::kBytes);
        if (g_scratchpad_buffer.at != ee_detail::direct(SCRATCHPAD_START)) {
            g_scratchpad_buffer.at = nullptr;
            throw std::runtime_error("EE memory: the scratchpad's fixed place could not be had");
        }
        std::memset(g_scratchpad_buffer.data(), 0, g_scratchpad_buffer.size());
#else
        g_scratchpad_buffer.resize(SCRATCHPAD_SIZE + EE_SLACK, 0);
#endif
    }
    static bool guard_read = false;  // (<PREFIX>BRIDGE_GUARD, read once)
    if (!guard_read) {
        guard_read = true;
        g_guard_on = bridge_guard_init();
        if (g_guard_on) g_fast_off |= FAST_OFF_GUARD;
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
        if (g_guard_on) std::fprintf(stderr, "[EE Memory] the bridge guard sees the slow path alone in this build: the accesses are direct\n");
#endif
    }
    fast_path_update();
}

void shutdown_memory() {
#if !(defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT)
    ::rac::platform::memory_release(g_ram_block, g_ram_reserved + EE_SLACK);
#endif
    g_ram_block = nullptr;
    g_ram_reserved = 0;
    RAM_SIZE = 0;
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
    g_scratchpad_buffer.at = nullptr;  // (the port's, as the RAM: there until the program ends)
#else
    g_scratchpad_buffer.clear();
    g_scratchpad_buffer.shrink_to_fit();
#endif
    fast_path_update();
}

bool g_ee_null_is_ram = false;
bool g_ee_oob_is_zero = false;

#if !(defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT)
// The journal: while on, the first access to each 4 KB page of RAM (and the page after it: an access through a
// pointer may run past the page's end) saves the page; the scratchpad is saved whole when it starts.
// (The direct form's, whose accesses nobody sees, is another: below.)
namespace {
constexpr u32 JPAGE = 4096;
bool g_journal_on = false;
std::vector<u8> g_journal_seen;    // per page: saved
std::vector<u32> g_journal_pages;  // the pages saved, in order
std::vector<u8> g_journal_data;    // their bytes (JPAGE each, in g_journal_pages' order)
std::vector<u8> g_journal_spr;

// The frame layer (ee_journal.h ee_frame_journal_start; docs/rollback-state.md section 2): a second journal, on for whole game
// frames, under the one above. Its own page table; while the one above is on too, the inline check reads that one's table,
// which is then also the AND of both (every page that one saves, the slow path saves here too), so the inline code is unchanged.
bool g_frame_on = false;
std::vector<u8> g_frame_seen;      // per page: saved this frame (one more entry, always set, past the last page)
EeFrameRecord g_frame;             // this frame's record so far
std::thread::id g_frame_thread;    // the game frames' thread (the one that last cut): other threads' accesses are counted, not saved
std::atomic<u64> g_frame_foreign{0};
u64 g_frame_barriers = 0;
void frame_seen_reset() {
    g_frame_seen.assign(RAM_SIZE / JPAGE + 1, 0);
    g_frame_seen.back() = 1;
}
void frame_touch(u32 phys, u32 size) {
    const u32 last = size != 0 ? (phys + size - 1) / JPAGE : phys / JPAGE + 1;
    for (u32 p = phys / JPAGE, e = std::min<u32>(last + 1, RAM_SIZE / JPAGE); p < e; ++p) {
        if (g_frame_seen[p] != 0) continue;
        if (std::this_thread::get_id() != g_frame_thread) {
            g_frame_foreign.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        g_frame_seen[p] = 1;
        g_frame.pages.push_back(p);
        const u8* src = g_ram_block + static_cast<size_t>(p) * JPAGE;
        g_frame.before.insert(g_frame.before.end(), src, src + JPAGE);
    }
}
// the inline check's table: the journal's while it is on (then the AND of both), else the frame layer's, else none
void jseen_update() {
    ee_detail::g_jseen = g_journal_on ? g_journal_seen.data() : g_frame_on ? g_frame_seen.data() : nullptr;
}
// (`size` != 0: the pages of [phys, phys + size) only; 0: the page and the next one)
void journal_touch(u32 phys, u32 size) {
    if (g_frame_on) frame_touch(phys, size);
    if (!g_journal_on) return;
    const u32 last = size != 0 ? (phys + size - 1) / JPAGE : phys / JPAGE + 1;
    for (u32 p = phys / JPAGE, e = std::min<u32>(last + 1, RAM_SIZE / JPAGE); p < e; ++p) {
        if (g_journal_seen[p] != 0) continue;
        g_journal_seen[p] = 1;
        g_journal_pages.push_back(p);
        const u8* src = g_ram_block + static_cast<size_t>(p) * JPAGE;
        // (host, <PREFIX>PERF_COPIES) the page appended as it is, not zero-filled first and copied over (=0: as before)
        static const bool append = std::getenv(RAC_ENV("PERF_COPIES")) == nullptr || std::atoi(std::getenv(RAC_ENV("PERF_COPIES"))) != 0;
        if (append) {
            g_journal_data.insert(g_journal_data.end(), src, src + JPAGE);
        } else {
            const size_t at = g_journal_data.size();
            g_journal_data.resize(at + JPAGE);
            std::memcpy(g_journal_data.data() + at, src, JPAGE);
        }
    }
}
}  // namespace

u32 g_unsaved_lo = 0, g_unsaved_hi = 0;  // (ee_journal_unsaved: pages marked saved for good, never copied)
void ee_journal_unsaved(u32 lo, u32 hi) {
    g_unsaved_lo = std::min<u32>(lo / JPAGE, RAM_SIZE / JPAGE);
    g_unsaved_hi = std::min<u32>(hi / JPAGE, RAM_SIZE / JPAGE);
    if (!g_journal_seen.empty())
        for (u32 p = 0; p < RAM_SIZE / JPAGE; ++p) g_journal_seen[p] = p >= g_unsaved_lo && p < g_unsaved_hi ? 1 : 0;
    if (g_frame_on)  // (the frame layer: those pages never saved; the others keep this frame's marks)
        for (u32 p = g_unsaved_lo; p < g_unsaved_hi; ++p) g_frame_seen[p] = 1;
}

void ee_journal_begin() {
    if (g_journal_on || RAM_SIZE == 0) return;
    if (g_journal_seen.empty()) {
        g_journal_seen.assign(RAM_SIZE / JPAGE + 1, 0);
        g_journal_seen.back() = 1;  // (past the last page: "saved", for the inline check of a page and the next)
        for (u32 p = g_unsaved_lo; p < g_unsaved_hi; ++p) g_journal_seen[p] = 1;
    }
    g_journal_pages.clear();
    g_journal_data.clear();
    g_journal_spr = g_scratchpad_buffer;
    g_journal_on = true;
    fast_path_off(FAST_OFF_JOURNAL, true);
    jseen_update();
}

size_t ee_journal_restore() {
    if (!g_journal_on) return 0;
    g_journal_on = false;
    jseen_update();
    fast_path_off(FAST_OFF_JOURNAL, g_frame_on);
    for (size_t i = 0; i < g_journal_pages.size(); ++i) {
        const u32 p = g_journal_pages[i];
        std::memcpy(g_ram_block + static_cast<size_t>(p) * JPAGE, g_journal_data.data() + i * JPAGE, JPAGE);
        g_journal_seen[p] = 0;
    }
    std::memcpy(g_scratchpad_buffer.data(), g_journal_spr.data(), g_scratchpad_buffer.size());  // (same buffer: the inline path's pointer stays)
    const size_t n = g_journal_pages.size();
    g_journal_pages.clear();
    return n;
}
#endif

namespace {
// the runs of bytes where `a` (before) and `b` (after) differ, at EE address `base`
void byte_runs(const u8* a, const u8* b, size_t n, u32 base, std::vector<EeByteRun>& out) {
    for (size_t i = 0; i < n;) {
        if (a[i] == b[i]) {
            ++i;
            // the equal stretches skipped 8 bytes at a time (the same runs: a run still starts at its first differing byte)
            while (i + 8 <= n) {
                u64 x, y;
                std::memcpy(&x, a + i, 8);
                std::memcpy(&y, b + i, 8);
                if (x != y) break;
                i += 8;
            }
            continue;
        }
        size_t e = i;
        while (e < n && a[e] != b[e]) ++e;
        out.push_back({base + static_cast<u32>(i), std::vector<u8>(a + i, a + e), std::vector<u8>(b + i, b + e)});
        i = e;
    }
}
}  // namespace

#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
// ---- The direct form's journal ----
// The accessors tell it nothing: it keeps the ranges it is told of (ee_journal_note), the RAM's and the scratchpad's, each as it was when
// told, no byte twice. Its end puts them back (restore) or hands over what changed in them (commit), and looks at nothing else.
// (testing) <PREFIX>WIIU_JCHECK=1, or =n for about one journal in n: the whole memory copied at the begin and compared at the end; a word
// that changed and that nobody told of is printed, then treated as told (the run goes on as it should). Slow: 1.1 s a journal on a Wii U.
namespace {
constexpr bool g_frame_on = false;
inline void journal_touch(u32, u32) {}

struct Noted {
    u32 at = 0, end = 0;  // [at, end) of EE memory
    size_t from = 0;      // where its bytes are in g_noted_bytes
};
bool g_journal_on = false;
std::vector<Noted> g_noted;
std::vector<u8> g_noted_bytes;
u32 g_noted_top = 0;  // (the highest end of them: a range past it needs no search)
u32 g_unsaved_lo = 0, g_unsaved_hi = 0;  // (ee_journal_unsaved's range, the check's alone here: nothing is kept that nobody told of)

// [lo, hi), its bytes at `bytes`, kept but for what g_noted's entries from the i-th on have already
void note(u32 lo, u32 hi, const u8* bytes, size_t i = 0) {
    if (lo >= g_noted_top) i = g_noted.size();
    for (; i < g_noted.size() && lo < hi; ++i) {
        const Noted n = g_noted[i];
        if (hi <= n.at || n.end <= lo) continue;
        if (lo < n.at) note(lo, n.at, bytes, i + 1);
        if (hi <= n.end) return;
        bytes += n.end - lo;
        lo = n.end;
    }
    if (lo >= hi) return;
    if (hi > g_noted_top) g_noted_top = hi;
    g_noted.push_back({lo, hi, g_noted_bytes.size()});
    g_noted_bytes.insert(g_noted_bytes.end(), bytes, bytes + (hi - lo));
}

// the check
std::vector<u8> g_check_ram, g_check_spr;
bool g_check_on = false;
const void* g_check_by = nullptr;  // (who began the journal)
u64 g_checked = 0, g_checked_bad = 0;
int check_every() {
    static const int n = std::getenv(RAC_ENV("WIIU_JCHECK")) != nullptr ? std::atoi(std::getenv(RAC_ENV("WIIU_JCHECK"))) : 0;
    return n;
}
void check_begin(const void* by) {
    static u32 pick = 0x2545f491u;  // (a random pick, not every n-th journal: a frame has the same few each time)
    pick ^= pick << 13, pick ^= pick >> 17, pick ^= pick << 5;
    if (pick % static_cast<u32>(check_every()) != 0) return;
    g_check_ram.assign(g_ram_block, g_ram_block + RAM_SIZE);
    g_check_spr.assign(g_scratchpad_buffer.begin(), g_scratchpad_buffer.end());
    g_check_by = by;
    g_check_on = true;
}
size_t check_part(const u8* before, const u8* now, size_t size, u32 base) {
    static std::vector<u32> printed;  // (each address once, the first 64)
    size_t bad = 0;
    for (size_t b = 0; b + 256 <= size; b += 256) {
        if (std::memcmp(before + b, now + b, 256) == 0) continue;
        for (size_t o = b; o < b + 256; o += 4) {
            u32 was, is;
            std::memcpy(&was, before + o, 4);
            std::memcpy(&is, now + o, 4);
            if (was == is) continue;
            const u32 at = base + static_cast<u32>(o);
            if (at >= g_unsaved_lo && at < g_unsaved_hi) continue;
            if (std::any_of(g_noted.begin(), g_noted.end(), [at](const Noted& n) { return at >= n.at && at < n.end; })) continue;
            ++bad;
            if (printed.size() < 64 && std::find(printed.begin(), printed.end(), at) == printed.end()) {
                printed.push_back(at);
                std::fprintf(stderr, "[ee journal] %08x written (%08x -> %08x) and nobody told (the journal begun by %p; ee_journal_begin is at %p)\n", at, was, is,
                             g_check_by, reinterpret_cast<const void*>(&ee_journal_begin));
            }
            note(at, at + 4, before + o);
        }
    }
    return bad;
}
void check_end() {
    g_check_on = false;
    const size_t bad = check_part(g_check_ram.data(), g_ram_block, RAM_SIZE, 0) +
                       check_part(g_check_spr.data(), g_scratchpad_buffer.data(), SCRATCHPAD_SIZE, SCRATCHPAD_START);
    if (bad != 0) ++g_checked_bad;
    if (++g_checked % 100 == 1 || (bad != 0 && g_checked_bad <= 8))
        std::fprintf(stderr, "[ee journal] %llu journals checked, %llu with writes nobody told of (this one: %zu words)\n",
                     static_cast<unsigned long long>(g_checked), static_cast<unsigned long long>(g_checked_bad), bad);
}
}  // namespace

void ee_journal_unsaved(u32 lo, u32 hi) {
    g_unsaved_lo = lo;
    g_unsaved_hi = hi;
}

void ee_journal_begin() {
    if (g_journal_on || RAM_SIZE == 0) return;
    g_noted.clear();
    g_noted_bytes.clear();
    g_noted_top = 0;
    g_journal_on = true;
    if (__builtin_expect(check_every() > 0, 0)) check_begin(__builtin_return_address(0));
}

// orig: (host) see ee_memory.h
void ee_journal_note(u32 vaddr, u32 size) {
    if (!g_journal_on || size == 0) return;
    const bool ram = vaddr < RAM_SIZE && size <= RAM_SIZE - vaddr;
    const bool spr = vaddr - SCRATCHPAD_START < SCRATCHPAD_SIZE && size <= SCRATCHPAD_SIZE - (vaddr - SCRATCHPAD_START);
    if (!ram && !spr) {
        static int printed = 0;
        if (printed++ < 8) std::fprintf(stderr, "[ee journal] told of %u bytes at %08x: no memory, left out\n", size, vaddr);
        return;
    }
    note(vaddr, vaddr + size, ee_detail::direct(vaddr));
}
void ee_journal_note_all() {
    ee_journal_note(0, RAM_SIZE);
    ee_journal_note(SCRATCHPAD_START, SCRATCHPAD_SIZE);
}

size_t ee_journal_restore() {
    if (!g_journal_on) return 0;
    if (g_check_on) check_end();
    g_journal_on = false;
    for (const Noted& n : g_noted) std::memcpy(ee_detail::direct(n.at), g_noted_bytes.data() + n.from, n.end - n.at);
    const size_t n = g_noted.size();
    g_noted.clear();
    return n;
}

size_t ee_journal_commit(std::vector<EeByteRun>& out) {
    if (!g_journal_on) return 0;
    if (g_check_on) check_end();
    g_journal_on = false;
    const size_t n0 = out.size();
    for (const Noted& n : g_noted) byte_runs(g_noted_bytes.data() + n.from, ee_detail::direct(n.at), n.end - n.at, n.at, out);
    g_noted.clear();
    return out.size() - n0;
}

bool ee_journal_active() { return g_journal_on; }

// The frame layer (ee_journal.h) keeps every page a game frame writes: here nothing sees them and nobody could tell. It never starts, and
// says so: its users find it not on, and no record at the cut.
void ee_frame_journal_start() {
    static u64 asked = 0;
    if (asked++ % 3600 == 0)
        std::fprintf(stderr,
                     "[ee journal] NOT STARTED: a journal of whole game frames (a second view, a drawing apart, a player's own menu) sees no write in this build, whose EE "
                     "memory is direct (RAC_KNOB_EE_DIRECT_BASE): what they write stays (asked %llu times)\n",
                     static_cast<unsigned long long>(asked));
}
bool ee_frame_journal_cut(EeFrameRecord&) { return false; }
void ee_frame_journal_stop() {}
bool ee_frame_journal_on() { return false; }
u64 ee_frame_journal_barriers() { return 0; }
#else
size_t ee_journal_commit(std::vector<EeByteRun>& out) {
    if (!g_journal_on) return 0;
    g_journal_on = false;
    jseen_update();
    fast_path_off(FAST_OFF_JOURNAL, g_frame_on);
    const size_t n0 = out.size();
    for (size_t i = 0; i < g_journal_pages.size(); ++i) {
        const u32 p = g_journal_pages[i];
        byte_runs(g_journal_data.data() + i * JPAGE, g_ram_block + static_cast<size_t>(p) * JPAGE, JPAGE, p * JPAGE, out);
        g_journal_seen[p] = 0;
    }
    byte_runs(g_journal_spr.data(), g_scratchpad_buffer.data(), SCRATCHPAD_SIZE, 0x70000000u, out);
    g_journal_pages.clear();
    return out.size() - n0;
}

bool ee_journal_active() { return g_journal_on; }

// orig: (host) see ee_journal.h
void ee_frame_journal_start() {
    if (g_frame_on || RAM_SIZE == 0 || g_journal_on) return;
    frame_seen_reset();
    for (u32 p = g_unsaved_lo; p < g_unsaved_hi; ++p) g_frame_seen[p] = 1;
    g_frame = {};
    g_frame.spr_before.assign(g_scratchpad_buffer.begin(), g_scratchpad_buffer.begin() + SCRATCHPAD_SIZE);  // (without the slack)
    g_frame_thread = std::this_thread::get_id();
    g_frame_foreign.store(0, std::memory_order_relaxed);
    g_frame_on = true;
    fast_path_off(FAST_OFF_JOURNAL, true);
    jseen_update();
}

// orig: (host) see ee_journal.h
bool ee_frame_journal_cut(EeFrameRecord& out) {
    if (!g_frame_on || g_journal_on) return false;
    out = std::move(g_frame);
    out.foreign = g_frame_foreign.exchange(0, std::memory_order_relaxed);
    g_frame_thread = std::this_thread::get_id();  // (the game frames may move between the main thread and the game thread)
    frame_seen_reset();  // (16 KB: cheaper to clear whole than to track the host-only range's changes)
    for (u32 p = g_unsaved_lo; p < g_unsaved_hi; ++p) g_frame_seen[p] = 1;
    jseen_update();      // (assign may have moved the table)
    g_frame = {};
    g_frame.spr_before.assign(g_scratchpad_buffer.begin(), g_scratchpad_buffer.begin() + SCRATCHPAD_SIZE);  // (without the slack)
    return true;
}

// orig: (host) see ee_journal.h
void ee_frame_journal_stop() {
    if (!g_frame_on || g_journal_on) return;
    g_frame_on = false;
    g_frame = {};
    g_frame_seen.clear();
    jseen_update();
    fast_path_off(FAST_OFF_JOURNAL, false);
}

bool ee_frame_journal_on() { return g_frame_on; }
u64 ee_frame_journal_barriers() { return g_frame_barriers; }
#endif

// (out of line: the bridge guard's caller is its return address, and its frame the start of the walk to the caller)
[[gnu::noinline]] void* ee_ram_ptr_slow(u32 vaddr, bool journal, u32 size) {
    if (vaddr == 0 && !g_ee_null_is_ram) {
        return nullptr;
    }
    
    // RAM region
    if (vaddr < RAM_SIZE) {
        if ((g_journal_on || g_frame_on) && journal) journal_touch(vaddr, size);
        if (__builtin_expect(g_guard_on, 0)) guard_access(vaddr, journal, size, __builtin_return_address(0), __builtin_dwarf_cfa());
        return g_ram_block + vaddr;
    }
    if (RAM_SIZE == 0) throw std::runtime_error("Virtual memory not initialized. Call init_memory() first.");
    
    // Scratchpad region
    if (vaddr >= SCRATCHPAD_START && vaddr < SCRATCHPAD_END) {
        if (g_scratchpad_buffer.empty()) {
            throw std::runtime_error("Virtual memory not initialized. Call init_memory() first.");
        }
        if (__builtin_expect(g_guard_on, 0)) guard_access(vaddr, journal, size, __builtin_return_address(0), __builtin_dwarf_cfa());
        return g_scratchpad_buffer.data() + (vaddr - SCRATCHPAD_START);
    }

    // kseg0 / kseg1 and the uncached RAM mirrors (the game runs in kernel mode: a stray pointer
    // such as 0x8xxxxxxx reads the 32 MB of RAM it mirrors, as on the EE and in the interpreter; while a session's
    // memory is on, the session's RAM: ee_mirror_phys)
    if ((vaddr >> 28) != 0x7) {
        const u32 phys = ee_mirror_phys(vaddr);
        if (phys != 0xffffffffu) {
            if ((g_journal_on || g_frame_on) && journal) journal_touch(phys, size);
            if (__builtin_expect(g_guard_on, 0)) guard_access(phys, journal, size, __builtin_return_address(0), __builtin_dwarf_cfa());
            return g_ram_block + phys;
        }
    }

    if (g_ee_oob_is_zero) {  // (the EE interpreter's way: an unmapped read gives 0, a write goes nowhere -- the oracle's random pvars hold floats where the code expects pointers)
        alignas(64) static u8 dummy[0x10000];
        std::memset(dummy + 0x7000, 0, 0x2000);
        return dummy + 0x8000;
    }
    ee_debug_backtrace();
    char hex[16];
    std::snprintf(hex, sizeof(hex), "%08x", vaddr);
    throw std::out_of_range(std::string("Pointer resolution out of bounds: 0x") + hex);
}

bool ee_is_valid_addr(u32 vaddr, u32 size) {
    if (vaddr == 0) {
        return false;
    }
    
    if (vaddr < RAM_SIZE) {
        return size <= RAM_SIZE - vaddr;  // (not vaddr + size: it wraps in 32 bits)
    }
    
    if (vaddr >= SCRATCHPAD_START && vaddr < SCRATCHPAD_END) {
        return size <= SCRATCHPAD_SIZE - (vaddr - SCRATCHPAD_START);
    }
    
    return false;
}

u8* ee_get_ram_base() {
    return RAM_SIZE == 0 ? nullptr : g_ram_block;
}

// orig: (host) see ee_memory.h
u32 ee_mirror_phys(u32 vaddr) {
    const u32 phys = vaddr & 0x1FFFFFFFu;
    if (RAM_SIZE == 0) return 0xffffffffu;
    if (RAM_SIZE <= RAM_BASE_SIZE) return phys < 0x10000000u ? phys & (g_host_classes ? RAM_BASE_SIZE - 1u : 0x01FFFFFFu) : 0xffffffffu;  // (the PS2's 32 MB)
    return phys < std::max<u32>(0x10000000u, RAM_SIZE) ? phys & (RAM_SIZE - 1u) : 0xffffffffu;
}

#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
// orig: (host) see ee_memory.h (ee_ram_ptr_slow's rule for the addresses that are neither the RAM nor the scratchpad)
u8* ee_direct_fold(u32 vaddr) {
    // (0x30000000.. too, the PS2's uncached accelerated RAM: ee_mirror_phys has no rule for it, and ee_ram_ptr_slow throws)
    const u32 phys = (vaddr >> 28) != 0x7 ? ee_mirror_phys((vaddr >> 28) == 0x3 ? vaddr & 0x0fffffffu : vaddr) : 0xffffffffu;
    return phys != 0xffffffffu ? g_ram_block + phys : nullptr;
}
#endif

namespace {
u8* g_aside = nullptr;  // (the block not in place; its pages cost memory once touched, as the RAM's)
u32 g_aside_size = 0;
std::vector<u8> g_aside_spr;
}  // namespace
// orig: (host) see ee_memory.h
bool ee_ram_aside_take() {
    if (RAM_SIZE == 0 || g_journal_on || g_frame_on) return false;
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
    if (g_aside != nullptr && g_aside_size != RAM_SIZE) {  // (a block as large as the RAM is, all of it memory at once)
        ::rac::platform::memory_release(g_aside, g_aside_size + EE_SLACK);
        g_aside = nullptr;
    }
    if (g_aside == nullptr) g_aside = static_cast<u8*>(::rac::platform::memory_reserve(RAM_SIZE + EE_SLACK));
#else
    if (g_aside == nullptr) g_aside = static_cast<u8*>(::rac::platform::memory_reserve(g_ram_reserved + EE_SLACK));
#endif
    if (g_aside == nullptr || !::rac::platform::memory_commit(g_aside, RAM_SIZE + EE_SLACK)) return false;
    std::memcpy(g_aside, g_ram_block, RAM_SIZE);
    g_aside_size = RAM_SIZE;
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
    g_aside_spr.assign(g_scratchpad_buffer.begin(), g_scratchpad_buffer.end());
#else
    g_aside_spr = g_scratchpad_buffer;
#endif
    return true;
}
// orig: (host) see ee_memory.h (the scratchpad by its bytes: pointers to its buffer are kept elsewhere)
bool ee_ram_aside_swap() {
    if (g_aside == nullptr || g_aside_size != RAM_SIZE || g_journal_on || g_frame_on) return false;
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
    {  // (the RAM stays at its fixed place: the bytes change places - the whole of both, 0.8 s on a Wii U)
        typedef double Pair __attribute__((may_alias));
        Pair* const a = reinterpret_cast<Pair*>(g_ram_block);
        Pair* const b = reinterpret_cast<Pair*>(g_aside);
        for (size_t i = 0; i < RAM_SIZE / sizeof(Pair); i += 4) {
            const double a0 = a[i], a1 = a[i + 1], a2 = a[i + 2], a3 = a[i + 3];
            const double b0 = b[i], b1 = b[i + 1], b2 = b[i + 2], b3 = b[i + 3];
            a[i] = b0, a[i + 1] = b1, a[i + 2] = b2, a[i + 3] = b3;
            b[i] = a0, b[i + 1] = a1, b[i + 2] = a2, b[i + 3] = a3;
        }
    }
#else
    std::swap(g_ram_block, g_aside);
#endif
    std::swap_ranges(g_scratchpad_buffer.begin(), g_scratchpad_buffer.end(), g_aside_spr.begin());
    fast_path_update();
    return true;
}
// orig: (host) see ee_memory.h
const u8* ee_ram_aside_base() { return g_aside; }

// orig: (host) see ee_memory.h
bool ee_session_memory(u32 bytes) {
    if (bytes == 0) bytes = RAM_BASE_SIZE;
    if (RAM_SIZE == 0 || g_journal_on || bytes < RAM_BASE_SIZE || bytes > g_ram_reserved || (bytes & (bytes - 1)) != 0) return false;
    if (bytes == RAM_SIZE) return true;
    if (bytes > RAM_SIZE) {
        if (!::rac::platform::memory_commit(g_ram_block, bytes + EE_SLACK)) return false;
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
        std::memset(g_ram_block + RAM_SIZE, 0, bytes - RAM_SIZE + EE_SLACK);  // (the port's memory: whatever it held)
#else
        std::memset(g_ram_block + RAM_SIZE, 0, EE_SLACK);  // (the end's slack is RAM from now on)
#endif
    } else {
        ::rac::platform::memory_discard(g_ram_block, bytes, RAM_SIZE + EE_SLACK);  // (zeros when a session's memory is on again)
        if (!::rac::platform::memory_commit(g_ram_block, bytes + EE_SLACK)) throw std::runtime_error("EE memory: the RAM's end could not be given back");
    }
    std::fprintf(stderr, "[EE Memory] %u MB (%s)\n", bytes >> 20, bytes > RAM_BASE_SIZE ? "a session's memory" : "as the original");
    RAM_SIZE = bytes;
#if !(defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT)  // (the direct form's journal has no table of pages)
    if (!g_journal_seen.empty()) {  // (the journal's page table: one entry a page, and the one past the last set)
        g_journal_seen.assign(RAM_SIZE / JPAGE + 1, 0);
        g_journal_seen.back() = 1;
        for (u32 p = g_unsaved_lo; p < g_unsaved_hi; ++p) g_journal_seen[p] = 1;
    }
    if (g_frame_on) {  // (a barrier: this frame's record is dropped, the history before it no longer applies)
        frame_seen_reset();
        for (u32 p = g_unsaved_lo; p < g_unsaved_hi; ++p) g_frame_seen[p] = 1;
        g_frame.pages.clear();
        g_frame.before.clear();
        g_frame.spr_before.assign(g_scratchpad_buffer.begin(), g_scratchpad_buffer.begin() + SCRATCHPAD_SIZE);  // (without the slack)
        ++g_frame_barriers;
    }
    jseen_update();
#endif
    fast_path_update();
    return true;
}

u8* ee_get_scratchpad_base() {
    return g_scratchpad_buffer.empty() ? nullptr : g_scratchpad_buffer.data();
}

void ee_debug_backtrace() {
    t_kept.count = ::rac::platform::capture_backtrace(t_kept.frames, 32);
    ++t_kept.serial;
    if (std::getenv("EE_BT") != nullptr) ::rac::platform::print_backtrace(32);
}

#else
// ---- rac3's ----

static std::vector<u8> g_ram_buffer;
static std::vector<u8> g_scratchpad_buffer;

constexpr u32 RAM_SIZE = 64 * 1024 * 1024; // 64MB
constexpr u32 SCRATCHPAD_SIZE = 16 * 1024;  // 16KB
constexpr u32 SCRATCHPAD_START = 0x70000000;
constexpr u32 SCRATCHPAD_END = 0x70004000;

namespace ee_detail {
u8* g_ram = nullptr;
u8* g_spr = nullptr;
u32 g_fast_last = 0;
u32 g_read_last = 0;
const u8* g_jseen = nullptr;
}  // namespace ee_detail
namespace {
// testing (<PREFIX>READ_WATCH=<lo>-<hi>,..: hex): the reads of those ranges noted with the host's call stack, by phase
// (ee_read_watch_phase); the inline read path then stops below the lowest range, every read above it takes the slow path
struct WatchRange {
    u32 lo, hi;
};
std::vector<WatchRange> g_watch;
u32 g_watch_floor = 0;
bool g_watch_read = false;
int g_watch_phase = -1;  // (-1: not noted, until the first draw frame)
struct WatchKey {
    int phase;
    u32 line;
    void* ret[4];
    bool operator<(const WatchKey& o) const {
        if (phase != o.phase) return phase < o.phase;
        if (line != o.line) return line < o.line;
        return std::memcmp(ret, o.ret, sizeof ret) < 0;
    }
};
std::map<WatchKey, u64> g_watch_hits;
bool g_watch_writes = false;  // (<PREFIX>WRITE_WATCH: the writes noted instead of the reads)
// (<PREFIX>ACCESS_MAP=<file>: per 16-byte line of RAM, bit 0 written in the draw frame, bit 1 read outside it, bit 2 written
// outside it; every access then takes the slow path; the map written at exit)
std::vector<u8> g_access;
const char* g_access_file = nullptr;
void watch_read() {
    g_watch_read = true;
    if ((g_access_file = std::getenv(RAC_ENV("ACCESS_MAP"))) != nullptr) {
        g_access.assign(RAM_SIZE / 16 / 2, 0);  // (32 MB of RAM)
        g_watch_floor = 0;
        std::fprintf(stderr, "[watch] the access map: every access on the slow path\n");
        return;
    }
    const char* e = std::getenv(RAC_ENV("READ_WATCH"));
    if (e == nullptr) {
        e = std::getenv(RAC_ENV("WRITE_WATCH"));
        g_watch_writes = e != nullptr;
    }
    if (e == nullptr) return;
    for (const char* p = e; *p != '\0';) {
        char* q = nullptr;
        const u32 lo = static_cast<u32>(std::strtoul(p, &q, 16));
        if (q == p || *q != '-') break;
        p = q + 1;
        const u32 hi = static_cast<u32>(std::strtoul(p, &q, 16));
        if (q == p) break;
        g_watch.push_back({lo, hi});
        p = *q == ',' ? q + 1 : q;
    }
    std::sort(g_watch.begin(), g_watch.end(), [](const WatchRange& a, const WatchRange& b) { return a.lo < b.lo; });
    g_watch_floor = RAM_SIZE - 1u;
    for (const WatchRange& r : g_watch) g_watch_floor = std::min(g_watch_floor, r.lo);
    if (!g_watch.empty()) std::fprintf(stderr, "[watch] %zu read ranges, the inline reads below %06x\n", g_watch.size(), g_watch_floor);
}
void watch_note(u32 vaddr) {
    if (g_watch_phase < 0) return;
    // (the ranges sorted by start, not overlapping: the last one starting at or below the address)
    const auto it = std::upper_bound(g_watch.begin(), g_watch.end(), vaddr, [](u32 a, const WatchRange& r) { return a < r.lo; });
    if (it == g_watch.begin() || vaddr >= std::prev(it)->hi) return;
    WatchKey k{};
    k.phase = g_watch_phase;
    static const bool exact = std::getenv(RAC_ENV("WATCH_EXACT")) != nullptr;  // (testing: the address itself, not its line)
    k.line = exact ? vaddr : vaddr & ~15u;
    if (g_watch_phase == 0 || g_watch_writes) {  // (the draw frame's reads counted by line only)
        void* bt[8] = {};
#if !defined(_WIN32) && !defined(__ANDROID__)
        const int n = backtrace(bt, 8);
#else
        const int n = 0;  // (no execinfo: the lines without the host's stack)
#endif
        for (int i = 0; i < 4 && i + 2 < n; ++i) k.ret[i] = bt[i + 2];
    }
    ++g_watch_hits[k];
}
// (M26) the bridge guard (rac/ps2/ee_guard.h): every access on the slow path, handed to it
EeGuardFn g_guard = nullptr;
// the inline path's view of the buffers, after each change of them
void fast_path_update(bool journal_on) {
    if (!g_watch_read) watch_read();
    ee_detail::g_ram = g_ram_buffer.empty() ? nullptr : g_ram_buffer.data();
    ee_detail::g_spr = g_scratchpad_buffer.empty() || g_guard != nullptr ? nullptr : g_scratchpad_buffer.data();
    const bool all = !g_access.empty() || g_guard != nullptr;
    ee_detail::g_fast_last = g_ram_buffer.empty() || journal_on || all ? 0u : (g_watch.empty() ? RAM_SIZE - 1u : g_watch_floor);
    ee_detail::g_read_last = g_ram_buffer.empty() || all ? 0u : (g_watch.empty() || g_watch_writes ? RAM_SIZE - 1u : g_watch_floor);
}
}  // namespace

void ee_guard_install(EeGuardFn fn) {
    g_guard = fn;
    fast_path_update(ee_journal_active());
}
bool ee_guard_installed() { return g_guard != nullptr; }

bool g_watch_stopped = false;
void ee_read_watch_phase(int phase) { g_watch_phase = g_watch_stopped ? -1 : phase; }
bool ee_read_watch_any() { return !g_access.empty() || !g_watch.empty(); }

void ee_read_watch_stop() {
    g_watch_stopped = true;
    g_watch_phase = -1;
}

void ee_read_watch_report() {
    if (!g_access.empty() && g_access_file != nullptr) {
        std::ofstream out(g_access_file, std::ios::binary);
        out.write(reinterpret_cast<const char*>(g_access.data()), static_cast<std::streamsize>(g_access.size()));
        std::fprintf(stderr, "[watch] the access map written: %s\n", g_access_file);
    }
    if (g_watch.empty()) return;
#if !defined(_WIN32)
    Dl_info di{};
    const uintptr_t base = dladdr(reinterpret_cast<void*>(&ee_read_watch_report), &di) != 0 ? reinterpret_cast<uintptr_t>(di.dli_fbase) : 0;
#else
    const uintptr_t base = 0;  // (no dladdr: the addresses as they are)
#endif
    std::fprintf(stderr, "[watch] %zu read sites (phase, line, the host's return addresses as offsets in the binary, reads):\n", g_watch_hits.size());
    for (const auto& [k, n] : g_watch_hits) {
        std::fprintf(stderr, "[watch] %d %06x", k.phase, k.line);
        for (void* r : k.ret) std::fprintf(stderr, " %lx", static_cast<unsigned long>(reinterpret_cast<uintptr_t>(r) - base));
        std::fprintf(stderr, " %llu\n", static_cast<unsigned long long>(n));
    }
}

void init_memory() {
    if (g_ram_buffer.empty()) {
        g_ram_buffer.resize(RAM_SIZE + EE_SLACK, 0);
        
        // Load the base ELF PT_LOAD segment if available
        // the disc's own boot ELF (SCUS_973.53, or the PAL disc's SCES_524.56), its PT_LOAD as its program
        // header gives it, as the PS2's kernel loads it (SCUS_973.53: the loader, offset 0x1000, 0xbb1fa bytes at 0x800000;
        // its .bss is left zero)
        const std::string elf_path = disc_boot_elf_path();
        std::ifstream file(elf_path, std::ios::binary);
        if (file.is_open()) {
            u32 ph[8] = {};
            u32 phoff = 0;
            file.seekg(0x1c, std::ios::beg);
            file.read(reinterpret_cast<char*>(&phoff), 4);
#if defined(RAC_PS2_EE_WORDS_BE) && RAC_PS2_EE_WORDS_BE
            phoff = elf_le32(phoff);
#endif
            file.seekg(phoff, std::ios::beg);
            file.read(reinterpret_cast<char*>(ph), sizeof ph);
#if defined(RAC_PS2_EE_WORDS_BE) && RAC_PS2_EE_WORDS_BE
            for (u32& f : ph) f = elf_le32(f);
#endif
            file.seekg(ph[1], std::ios::beg);
            const u32 segment_vaddr = ph[2];
            const u32 segment_size = ph[4];
            if (segment_vaddr <= RAM_SIZE && segment_size <= RAM_SIZE - segment_vaddr) {  // (no sum that wraps: a damaged file)
#if defined(RAC_PS2_EE_WORDS_BE) && RAC_PS2_EE_WORDS_BE
                std::vector<char> seg(segment_size);
                file.read(seg.data(), segment_size);
                ee_bytes_to_words(g_ram_buffer.data(), segment_vaddr, seg.data(), segment_size);
#else
                file.read(reinterpret_cast<char*>(g_ram_buffer.data() + segment_vaddr), segment_size);
#endif
                std::cout << "[EE Memory] Loaded base ELF segment (size: " << segment_size << " bytes) to 0x" << std::hex << segment_vaddr << std::dec << std::endl;
            }
        } else if (!elf_path.empty()) {  // (empty: the game loads its ELF itself)
            std::cerr << "[EE Memory] WARNING: Could not open base ELF dump: " << elf_path << std::endl;
        }
    }
    if (g_scratchpad_buffer.empty()) {
        g_scratchpad_buffer.resize(SCRATCHPAD_SIZE + EE_SLACK, 0);
    }
    fast_path_update(false);
}

void shutdown_memory() {
    g_ram_buffer.clear();
    g_ram_buffer.shrink_to_fit();
    g_scratchpad_buffer.clear();
    g_scratchpad_buffer.shrink_to_fit();
    fast_path_update(false);
}

// (M24) bytes appended to a vector by resize and memcpy: vector<uint8_t>::insert of a pointer range compiles to a byte loop here
// (GCC 15, -O2), a tenth of the game thread's time on level 1 in the stream captures and the journal
[[maybe_unused]] inline void append_bytes(std::vector<uint8_t>& v, const uint8_t* b, const uint8_t* e) {
    const size_t at = v.size(), n = static_cast<size_t>(e - b);
    v.resize(at + n);
    if (n != 0) std::memcpy(v.data() + at, b, n);
}
bool g_ee_null_is_ram = false;
bool g_ee_oob_is_zero = false;

// The journal: while on, the first access to each 4 KB page of RAM (and the page after it: an access through a
// pointer may run past the page's end) saves the page; the scratchpad is saved whole when it starts.
namespace {
constexpr u32 JPAGE = 4096;
bool g_journal_on = false;
std::vector<u8> g_journal_seen;    // per page: saved
std::vector<u32> g_journal_pages;  // the pages saved, in order
std::vector<u8> g_journal_data;    // their bytes (JPAGE each, in g_journal_pages' order)
std::vector<u8> g_journal_spr;
u32 g_skip_lo = 0, g_skip_hi = 0;  // (ee_journal_skip: pages [lo, hi) of the next journal)
bool g_skip_undo = false;
EeJournalSkipFn g_skip_fn = nullptr;
void* g_skip_ctx = nullptr;
// (M31, ee_journal_known) per page: noted, not saved (the caller has its bytes before); the pages so marked
std::vector<u8> g_known;
std::vector<u32> g_known_pages;
bool g_known_pending = false, g_known_on = false;  // (set for the next journal; the journal going on uses them)
size_t g_known_noted = 0;                           // (the journal going on: its pages noted without bytes)
void known_clear() {
    for (const u32 p : g_known_pages) g_known[p] = 0;
    g_known_pages.clear();
    g_known_pending = g_known_on = false;
    g_known_noted = 0;
}
// (`size` != 0: the pages of [phys, phys + size) only; 0: the page and the next one)
void journal_touch(u32 phys, u32 size) {
    const u32 last = size != 0 ? (phys + size - 1) / JPAGE : phys / JPAGE + 1;
    for (u32 p = phys / JPAGE, e = std::min<u32>(last + 1, RAM_SIZE / JPAGE); p < e; ++p) {
        if (g_journal_seen[p] != 0) continue;
        g_journal_seen[p] = 1;
        if (g_known_on && g_known[p] != 0) {  // (M31: noted, not saved)
            g_journal_pages.push_back(p | 0x40000000u);
            ++g_known_noted;
            continue;
        }
        if (p >= g_skip_lo && p < g_skip_hi && !g_skip_undo && g_skip_fn == nullptr) {  // (not saved: ee_journal_skip; seen, cleared at the end)
            g_journal_pages.push_back(p | 0x80000000u);
            continue;
        }
        g_journal_pages.push_back(p);
        const u8* src = g_ram_buffer.data() + static_cast<size_t>(p) * JPAGE;
        // (host, M8: rac1's PERF_COPIES) the page appended as it is, not zero-filled first and copied over (<PREFIX>PERF_COPIES=0: as
        // before): the widened view's picture run journals every draw frame
        static const bool append = std::getenv(RAC_ENV("PERF_COPIES")) == nullptr || std::atoi(std::getenv(RAC_ENV("PERF_COPIES"))) != 0;
        if (append) {
            append_bytes(g_journal_data, src, src + JPAGE);
        } else {
            const size_t at = g_journal_data.size();
            g_journal_data.resize(at + JPAGE);
            std::memcpy(g_journal_data.data() + at, src, JPAGE);
        }
    }
}
}  // namespace

void ee_journal_known(const std::vector<u32>& pages) {
    if (g_journal_on) return;  // (for the next journal only)
    if (g_known.empty()) g_known.assign(RAM_SIZE / JPAGE, 0);
    known_clear();
    for (const u32 p : pages)
        if (p < RAM_SIZE / JPAGE && g_known[p] == 0) {
            g_known[p] = 1;
            g_known_pages.push_back(p);
        }
    g_known_pending = !g_known_pages.empty();
}

void ee_journal_skip(u32 lo, u32 hi, bool undo, EeJournalSkipFn fn, void* ctx) {
    g_skip_lo = (lo + JPAGE - 1) / JPAGE;
    g_skip_hi = hi / JPAGE;
    g_skip_undo = undo;
    g_skip_fn = fn;
    g_skip_ctx = ctx;
}

void ee_journal_begin() {
    if (g_journal_on || g_ram_buffer.empty()) return;
    if (g_journal_seen.empty()) {
        g_journal_seen.assign(RAM_SIZE / JPAGE + 1, 0);
        g_journal_seen.back() = 1;  // (past the last page: "saved", for the inline check of a page and the next)
    }
    g_journal_pages.clear();
    g_journal_data.clear();
    g_journal_spr = g_scratchpad_buffer;
    g_known_on = g_known_pending;  // (M31: ee_journal_known's pages, for this journal)
    g_known_pending = false;
    g_known_noted = 0;
    g_journal_on = true;
    fast_path_update(true);
    ee_detail::g_jseen = g_journal_seen.data();
}

size_t ee_journal_restore() {
    if (!g_journal_on) return 0;
    if (g_known_noted != 0) {  // (ee_journal_known: pages not saved, nothing to put back from)
        std::fprintf(stderr, "[ee_journal] restore of a journal with pages not saved (ee_journal_known)\n");
        std::abort();
    }
    known_clear();
    g_journal_on = false;
    ee_detail::g_jseen = nullptr;
    fast_path_update(false);
    size_t k = 0;  // (the saved pages' index in g_journal_data)
    for (size_t i = 0; i < g_journal_pages.size(); ++i) {
        const u32 p = g_journal_pages[i] & 0x7fffffffu;
        g_journal_seen[p] = 0;
        if ((g_journal_pages[i] & 0x80000000u) != 0) continue;
        std::memcpy(g_ram_buffer.data() + static_cast<size_t>(p) * JPAGE, g_journal_data.data() + k++ * JPAGE, JPAGE);
    }
    g_skip_lo = g_skip_hi = 0;
    g_skip_fn = nullptr;
    std::memcpy(g_scratchpad_buffer.data(), g_journal_spr.data(), g_scratchpad_buffer.size());  // (same buffer: the inline path's pointer stays)
    const size_t n = g_journal_pages.size();
    g_journal_pages.clear();
    return n;
}

namespace {
// the runs of bytes where `a` (before) and `b` (after) differ, at EE address `base`
void byte_runs(const u8* a, const u8* b, size_t n, u32 base, std::vector<EeByteRun>& out) {
    for (size_t i = 0; i < n;) {
        if (a[i] == b[i]) {
            ++i;
            // the equal stretches skipped 8 bytes at a time (the same runs: a run still starts at its first differing byte)
            while (i + 8 <= n) {
                u64 x, y;
                std::memcpy(&x, a + i, 8);
                std::memcpy(&y, b + i, 8);
                if (x != y) break;
                i += 8;
            }
            continue;
        }
        size_t e = i;
        while (e < n && a[e] != b[e]) ++e;
        out.push_back({base + static_cast<u32>(i), std::vector<u8>(a + i, a + e), std::vector<u8>(b + i, b + e)});
        i = e;
    }
}
}  // namespace

size_t ee_journal_commit(std::vector<EeByteRun>& out) {
    if (!g_journal_on) return 0;
    if (g_known_noted != 0) {  // (ee_journal_known: pages not saved, no runs to make)
        std::fprintf(stderr, "[ee_journal] commit of a journal with pages not saved (ee_journal_known)\n");
        std::abort();
    }
    known_clear();
    g_journal_on = false;
    ee_detail::g_jseen = nullptr;
    fast_path_update(false);
    const size_t n0 = out.size();
    size_t k = 0;  // (the saved pages' index in g_journal_data)
    for (size_t i = 0; i < g_journal_pages.size(); ++i) {
        const u32 p = g_journal_pages[i] & 0x7fffffffu;
        g_journal_seen[p] = 0;
        if ((g_journal_pages[i] & 0x80000000u) != 0) {  // (skipped, not saved)
            if (g_skip_fn != nullptr) g_skip_fn(p * JPAGE, nullptr, g_skip_ctx);
            continue;
        }
        const u8* saved = g_journal_data.data() + k++ * JPAGE;
        if (p >= g_skip_lo && p < g_skip_hi) {  // (skipped, saved: handed over, put back when `undo`)
            if (g_skip_fn != nullptr) g_skip_fn(p * JPAGE, saved, g_skip_ctx);
            if (g_skip_undo) std::memcpy(g_ram_buffer.data() + static_cast<size_t>(p) * JPAGE, saved, JPAGE);
            continue;
        }
        byte_runs(saved, g_ram_buffer.data() + static_cast<size_t>(p) * JPAGE, JPAGE, p * JPAGE, out);
    }
    g_skip_lo = g_skip_hi = 0;
    g_skip_fn = nullptr;
    byte_runs(g_journal_spr.data(), g_scratchpad_buffer.data(), SCRATCHPAD_SIZE, 0x70000000u, out);
    g_journal_pages.clear();
    return out.size() - n0;
}

bool ee_journal_end_pages(std::vector<u32>& pages, std::vector<u8>& saved, std::vector<u8>& spr_saved) {
    if (!g_journal_on || g_skip_lo != g_skip_hi || g_skip_fn != nullptr) return false;
    g_journal_on = false;
    ee_detail::g_jseen = nullptr;
    fast_path_update(false);
    for (const u32 p : g_journal_pages) g_journal_seen[p & 0x3fffffffu] = 0;
    known_clear();
    pages.swap(g_journal_pages);
    saved.swap(g_journal_data);
    spr_saved.swap(g_journal_spr);
    g_journal_pages.clear();
    g_journal_data.clear();
    return true;
}

bool ee_journal_active() { return g_journal_on; }

// (M26) an access the slow path resolved, to the bridge guard: `journal` false a read (ee_ram_ptr_read), a size a write
// (ee_ram_ptr_write), else a pointer (ee_ram_ptr)
namespace {
inline void guard_hand(u32 addr, bool journal, u32 size, const void* caller, const void* cfa) {
    g_guard(addr, size, !journal ? EeAccess::Read : size != 0 ? EeAccess::Write : EeAccess::Pointer, caller, cfa);
}
}  // namespace

void* ee_ram_ptr_slow(u32 vaddr, bool journal, u32 size) {
    if (vaddr == 0 && !g_ee_null_is_ram) {
        return nullptr;
    }
    
    // RAM region
    if (vaddr < RAM_SIZE) {
        if (!g_access.empty()) {
            if (g_watch_phase >= 0 && vaddr < g_access.size() * 16) g_access[vaddr >> 4] |= journal ? (g_watch_phase == 1 ? 1 : 4) : (g_watch_phase == 1 ? 0 : 2);
        } else if (journal == g_watch_writes && !g_watch.empty() && vaddr > g_watch_floor) {
            watch_note(vaddr);
        }
        if (g_ram_buffer.empty()) {
            throw std::runtime_error("Virtual memory not initialized. Call init_memory() first.");
        }
        if (g_journal_on && journal) journal_touch(vaddr, size);
        if (__builtin_expect(g_guard != nullptr, 0)) guard_hand(vaddr, journal, size, __builtin_return_address(0), __builtin_dwarf_cfa());
        return g_ram_buffer.data() + vaddr;
    }
    
    // Scratchpad region
    if (vaddr >= SCRATCHPAD_START && vaddr < SCRATCHPAD_END) {
        if (g_scratchpad_buffer.empty()) {
            throw std::runtime_error("Virtual memory not initialized. Call init_memory() first.");
        }
        if (__builtin_expect(g_guard != nullptr, 0)) guard_hand(vaddr, journal, size, __builtin_return_address(0), __builtin_dwarf_cfa());
        return g_scratchpad_buffer.data() + (vaddr - SCRATCHPAD_START);
    }

    // kseg0 / kseg1 and the uncached RAM mirrors (the game runs in kernel mode: a stray pointer
    // such as 0x8xxxxxxx reads the 32 MB of RAM it mirrors, as on the EE and in the interpreter)
    if ((vaddr >> 28) != 0x7) {
        const u32 phys = vaddr & 0x1FFFFFFFu;
        if (phys < 0x10000000u && !g_ram_buffer.empty()) {
            if (g_journal_on && journal) journal_touch(phys & 0x01FFFFFFu, size);
            if (__builtin_expect(g_guard != nullptr, 0))
                guard_hand(phys & 0x01FFFFFFu, journal, size, __builtin_return_address(0), __builtin_dwarf_cfa());
            return g_ram_buffer.data() + (phys & 0x01FFFFFFu);
        }
    }

    if (g_ee_oob_is_zero) {  // (the EE interpreter's way: an unmapped read gives 0, a write goes nowhere -- the oracle's random pvars hold floats where the code expects pointers)
        alignas(64) static u8 dummy[0x10000];
        std::memset(dummy + 0x7000, 0, 0x2000);
        return dummy + 0x8000;
    }
    ee_debug_backtrace();
    char hex[16];
    std::snprintf(hex, sizeof(hex), "%08x", vaddr);
    throw std::out_of_range(std::string("Pointer resolution out of bounds: 0x") + hex);
}

const void* ee_ram_ptr_const(u32 vaddr) {
    return ee_ram_ptr(vaddr);
}

bool ee_is_valid_addr(u32 vaddr, u32 size) {
    if (vaddr == 0) {
        return false;
    }
    
    if (vaddr < RAM_SIZE) {
        return size <= RAM_SIZE - vaddr;  // (not vaddr + size: it wraps in 32 bits)
    }
    
    if (vaddr >= SCRATCHPAD_START && vaddr < SCRATCHPAD_END) {
        return size <= SCRATCHPAD_SIZE - (vaddr - SCRATCHPAD_START);
    }
    
    return false;
}

u8* ee_get_ram_base() {
    return g_ram_buffer.empty() ? nullptr : g_ram_buffer.data();
}

u8* ee_get_scratchpad_base() {
    return g_scratchpad_buffer.empty() ? nullptr : g_scratchpad_buffer.data();
}

void ee_debug_backtrace() {
    t_kept.count = ::rac::platform::capture_backtrace(t_kept.frames, 32);
    ++t_kept.serial;
    if (std::getenv("EE_BT") != nullptr) ::rac::platform::print_backtrace(32);
}

#endif

unsigned long long ee_debug_backtrace_serial() { return t_kept.serial; }

void ee_debug_backtrace_print_kept(const char* why) {
    if (t_kept.count <= 0) return;
    std::fprintf(stderr, "[ee] %s: where the last bad EE address was met on this thread\n", why != nullptr ? why : "an error");
    ::rac::platform::print_backtrace_frames(t_kept.frames, t_kept.count);
    std::fflush(stderr);
}

void* ee_ram_ptr_range(u32 vaddr, size_t n, bool write) {
    if (n <= RAM_SIZE) {
        void* const ptr = ee_ram_ptr_slow(vaddr, write, static_cast<u32>(n));
        if (ptr == nullptr) return nullptr;  // (a null address: the caller's error)
        const u8* const p = static_cast<const u8*>(ptr);
        const u8* const ram = ee_get_ram_base();
        const u8* const spr = ee_get_scratchpad_base();
        ptrdiff_t left = 0x8000;  // (g_ee_oob_is_zero's scratch, from its middle)
        if (p >= ram && p < ram + RAM_SIZE) left = ram + RAM_SIZE - p;
        else if (p >= spr && p < spr + SCRATCHPAD_SIZE) left = spr + SCRATCHPAD_SIZE - p;
        if (n <= static_cast<size_t>(left)) return ptr;
    }
    ee_debug_backtrace();
    char text[96];
    std::snprintf(text, sizeof text, "EE memory: %zu bytes at 0x%08x run past the end", n, vaddr);
    throw std::out_of_range(text);
}

#if defined(RAC_PS2_EE_WORDS_BE) && RAC_PS2_EE_WORDS_BE
// ---- EE memory as host-native words on a big-endian host (ee_memory.h; rac1 port/wiiu's) ----
void ee_bytes_to_words(u8* base, size_t off, const void* src, size_t n) {
    const u8* s = static_cast<const u8*>(src);
    size_t i = 0;
    for (; i < n && ((off + i) & 3) != 0; i++) base[(off + i) ^ 3] = s[i];
    for (; i + 4 <= n; i += 4) {
        const u32 w = static_cast<u32>(s[i]) | static_cast<u32>(s[i + 1]) << 8 | static_cast<u32>(s[i + 2]) << 16 | static_cast<u32>(s[i + 3]) << 24;
        std::memcpy(base + off + i, &w, 4);
    }
    for (; i < n; i++) base[(off + i) ^ 3] = s[i];
}

void ee_words_to_bytes(void* dst, const u8* base, size_t off, size_t n) {
    u8* d = static_cast<u8*>(dst);
    size_t i = 0;
    for (; i < n && ((off + i) & 3) != 0; i++) d[i] = base[(off + i) ^ 3];
    for (; i + 4 <= n; i += 4) {
        u32 w;
        std::memcpy(&w, base + off + i, 4);
        d[i] = static_cast<u8>(w);
        d[i + 1] = static_cast<u8>(w >> 8);
        d[i + 2] = static_cast<u8>(w >> 16);
        d[i + 3] = static_cast<u8>(w >> 24);
    }
    for (; i < n; i++) d[i] = base[(off + i) ^ 3];
}

void ee_copy_in(u32 vaddr, const void* src, size_t n) {
    if (n == 0) return;
    u8* p = static_cast<u8*>(n <= EE_SLACK ? ee_ram_ptr_write(vaddr, static_cast<u32>(n)) : ee_ram_ptr_range(vaddr, n, true));
    if (p == nullptr) throw std::runtime_error("Attempted write to null pointer");
    ee_bytes_to_words(p - (vaddr & 3u), vaddr & 3u, src, n);
}

void ee_copy_out(void* dst, u32 vaddr, size_t n) {
    if (n == 0) return;
    const u8* p = static_cast<const u8*>(n <= EE_SLACK ? ee_ram_ptr_read(vaddr) : ee_ram_ptr_range(vaddr, n, false));
    if (p == nullptr) throw std::runtime_error("Attempted read from null pointer");
    ee_words_to_bytes(dst, p - (vaddr & 3u), vaddr & 3u, n);
}

void ee_zero(u32 vaddr, size_t n) {
    if (n == 0) return;
    u8* p = static_cast<u8*>(n <= EE_SLACK ? ee_ram_ptr_write(vaddr, static_cast<u32>(n)) : ee_ram_ptr_range(vaddr, n, true));
    if (p == nullptr) throw std::runtime_error("Attempted write to null pointer");
    u8* base = p - (vaddr & 3u);
    size_t i = 0;
    const size_t off = vaddr & 3u;
    for (; i < n && ((off + i) & 3) != 0; i++) base[(off + i) ^ 3] = 0;
    const size_t whole = (n - i) & ~size_t{3};
    std::memset(base + off + i, 0, whole);
    for (i += whole; i < n; i++) base[(off + i) ^ 3] = 0;
}

const u8* ee_bytes_view(u32 vaddr, size_t n, std::vector<u8>& tmp) {
    tmp.resize(n);
    ee_copy_out(tmp.data(), vaddr, n);
    return tmp.data();
}
#endif

}  // namespace RAC_PS2_NS
