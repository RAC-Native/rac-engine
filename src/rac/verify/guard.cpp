// The bridge guard's core (see guard.h).
#include <rac/verify/guard.h>

#include <rac/core/env.h>
#include <rac/platform/platform.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// RAC_KNOB_GUARD_FULL: 0 (unset) the core alone, 1 also the part of guard.h's GuardExtra (src/rac/verify/CMakeLists.txt)
#if !defined(RAC_KNOB_GUARD_FULL)
#define RAC_KNOB_GUARD_FULL 0
#endif

#if RAC_KNOB_GUARD_FULL
// (the Wii U, as Windows: no shared file mapping, the census written at a normal exit)
#if !defined(_WIN32) && !defined(__WIIU__)
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif
#if defined(__GNUC__) && (defined(__linux__) || defined(__APPLE__))
#include <unwind.h>
#define RAC_GUARD_UNWIND 1
#endif
#if defined(__linux__)
#include <elf.h>
#endif
#elif defined(__linux__) && !defined(__ANDROID__)
#include <elf.h>
#include <execinfo.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <unwind.h>
#define RAC_GUARD_LINUX 1
#endif

namespace rac::verify {

namespace {

#if RAC_KNOB_GUARD_FULL
enum class Mode { Off, Census, Trap, Game };
#else
enum class Mode { Off, Census, Trap };
#endif

struct Spec {
    int id = 0;
    bool absolute = false;
    uint32_t lo = 0, hi = 0;
#if RAC_KNOB_GUARD_FULL
    std::string table;  // `name@ table`: derived from it (else empty)
#endif
};
struct Piece {
    uint32_t lo, hi;
    int id;
};
struct Table {
    std::vector<Piece> pieces;  // sorted, disjoint
#if RAC_KNOB_GUARD_FULL
    std::vector<GuardRange> sources;  // the words the derived ranges are read from (a write there: derive again)
#endif
    uint32_t gen = 0;           // the game's generation() it was made for
};

constexpr int kMaxRanges = (65536 - 0x400) / 48;
constexpr uint32_t kHeaderBytes = 65536;
#if RAC_KNOB_GUARD_FULL
uint32_t kSlots = 1u << 18;  // (the game's own mode has its own table)
uint32_t g_slot_words = 2;
constexpr uint32_t kRefreshEvery = 1u << 20;
#else
constexpr uint32_t kSlots = 1u << 18;
#endif

GuardGame g_game{};
Mode g_mode = Mode::Off;
std::string g_census_path;
std::string g_ranges_arg;
std::vector<std::string> g_names;
std::vector<Spec> g_specs;

std::mutex g_table_mutex;
std::atomic<const Table*> g_table{nullptr};
std::vector<const Table*> g_old_tables;  // (kept: another thread may still read one)

uint8_t* g_census = nullptr;  // header, then the slots
uint64_t* g_slots = nullptr;  // pairs (key, count)
uintptr_t g_anchor = 0;
std::unordered_set<uintptr_t> g_accessors;  // the memory accessors' starts

thread_local int t_scope = 0;  // BridgeScope depth
thread_local bool t_in_guard = false;

#if RAC_KNOB_GUARD_FULL
GuardExtra g_extra{};
bool g_has_derived = false;
std::atomic<bool> g_dirty{true};    // the derived ranges may have changed
thread_local uint32_t t_count = 0;  // accesses seen by this thread (the periodic re-derivation)
GuardLentFn g_lent[4] = {};

bool lent_now(uint32_t addr, uint32_t size) {
    for (const GuardLentFn fn : g_lent)
        if (fn != nullptr && fn(addr, size)) return true;
    return false;
}
#endif

uint32_t parse_hex(const std::string& s, bool* ok) {
    char* end = nullptr;
    const unsigned long v = std::strtoul(s.c_str(), &end, 16);
    *ok = end != nullptr && *end == 0 && !s.empty();
    return static_cast<uint32_t>(v);
}

int name_id(const std::string& name) {
    for (size_t i = 0; i < g_names.size(); ++i)
        if (g_names[i] == name) return static_cast<int>(i);
    g_names.push_back(name);
    return static_cast<int>(g_names.size() - 1);
}

bool parse_ranges(const std::string& text, const std::string& where) {
    std::istringstream in(text);
    std::string line;
    int n = 0;
    while (std::getline(in, line)) {
        ++n;
        if (const auto h = line.find('#'); h != std::string::npos) line.resize(h);
        std::istringstream s(line);
        std::string name, a, b;
        if (!(s >> name)) continue;
        Spec spec;
#if RAC_KNOB_GUARD_FULL
        if (name.back() == '@') {
            name.pop_back();
            s >> spec.table;
            g_has_derived = true;
            if (g_extra.derived == nullptr || !g_extra.derived(spec.table) || name.empty()) {
                std::fprintf(stderr, "[bridge-guard] %s line %d not understood: %s\n", where.c_str(), n, line.c_str());
                return false;
            }
            spec.id = name_id(name);
            g_specs.push_back(spec);
            continue;
        }
#endif
        if (name.back() == '!') {
            name.pop_back();
            spec.absolute = true;
        }
        bool ok1 = false, ok2 = false;
        if (s >> a >> b) {
            spec.lo = parse_hex(a, &ok1);
            spec.hi = parse_hex(b, &ok2);
        }
        if (!ok1 || !ok2 || spec.lo >= spec.hi || name.empty()) {
            std::fprintf(stderr, "[bridge-guard] %s line %d not understood: %s\n", where.c_str(), n, line.c_str());
            return false;
        }
        spec.id = name_id(name);
        g_specs.push_back(spec);
    }
    return true;
}

// the map's [lo, hi) on the level in memory: one piece when the map moves it whole, else word by word (0: not on this level)
void translate(const Spec& spec, std::vector<Piece>& out) {
    const uint32_t lo = g_game.address(spec.lo), last = g_game.address(spec.hi - 1);
    if ((RAC_KNOB_GUARD_FULL || lo != 0) && last >= lo && last - lo == spec.hi - 1 - spec.lo) {
        out.push_back({lo, last + 1, spec.id});
        return;
    }
    for (uint32_t a = spec.lo; a < spec.hi; a += 4) {
        const uint32_t t = g_game.address(a);
#if !RAC_KNOB_GUARD_FULL
        if (t == 0) continue;
#endif
        const uint32_t n = std::min<uint32_t>(4, spec.hi - a);
        if (!out.empty() && out.back().id == spec.id && out.back().hi == t)
            out.back().hi = t + n;
        else
            out.push_back({t, t + n, spec.id});
    }
}

#if RAC_KNOB_GUARD_FULL
int derived_name_id(const std::string& name, int table_id);
#endif

const Table* build_table(uint32_t gen) {
    auto* t = new Table;
    t->gen = gen;
    for (const Spec& s : g_specs) {
        if (s.absolute)
            t->pieces.push_back({s.lo, s.hi, s.id});
#if RAC_KNOB_GUARD_FULL
        else if (!s.table.empty() && g_extra.derive_named != nullptr) {
            std::vector<GuardNamedRange> pieces;
            g_extra.derive_named(s.table, pieces, t->sources);
            for (const GuardNamedRange& r : pieces) t->pieces.push_back({r.lo, r.hi, r.name.empty() ? s.id : derived_name_id(r.name, s.id)});
        } else if (!s.table.empty()) {
            std::vector<GuardRange> pieces;
            g_extra.derive(s.table, pieces, t->sources);
            for (const GuardRange& r : pieces) t->pieces.push_back({r.lo, r.hi, s.id});
        }
#endif
        else
            translate(s, t->pieces);
    }
    std::stable_sort(t->pieces.begin(), t->pieces.end(), [](const Piece& a, const Piece& b) { return a.lo < b.lo; });
    std::vector<Piece> merged;
    for (Piece p : t->pieces) {
        if (!merged.empty() && merged.back().id == p.id && p.lo <= merged.back().hi) {
            merged.back().hi = std::max(merged.back().hi, p.hi);
            continue;
        }
        if (!merged.empty() && p.lo < merged.back().hi) {
            static int warned = 0;
            if (warned++ < 8)
                std::fprintf(stderr, "[bridge-guard] %s [%08x, %08x) overlaps %s: the earlier keeps the bytes\n", g_names[p.id].c_str(), p.lo, p.hi,
                             g_names[merged.back().id].c_str());
            p.lo = merged.back().hi;
            if (p.lo >= p.hi) continue;
        }
        merged.push_back(p);
    }
    t->pieces = std::move(merged);
    return t;
}

#if RAC_KNOB_GUARD_FULL
bool same_pieces(const Table* a, const Table* b) {
    if (a == nullptr || b == nullptr) return false;
    return std::equal(a->pieces.begin(), a->pieces.end(), b->pieces.begin(), b->pieces.end(),
                      [](const Piece& p, const Piece& q) { return p.lo == q.lo && p.hi == q.hi && p.id == q.id; }) &&
           std::equal(a->sources.begin(), a->sources.end(), b->sources.begin(), b->sources.end(),
                      [](const GuardRange& p, const GuardRange& q) { return p.lo == q.lo && p.hi == q.hi; });
}

// the ranges on the current map (made again when it changed, or the derived ranges may have)
const Table* current_table() {
    const Table* t = g_table.load(std::memory_order_acquire);
    if (t != nullptr && t->gen == g_game.generation() && !g_dirty.load(std::memory_order_relaxed)) return t;
    std::lock_guard<std::mutex> lock(g_table_mutex);
    t = g_table.load(std::memory_order_acquire);
    if (t != nullptr && t->gen == g_game.generation() && !g_dirty.load(std::memory_order_relaxed)) return t;
    g_dirty.store(false, std::memory_order_relaxed);
    const Table* n = build_table(g_game.generation());
    if (same_pieces(n, t) && t->gen == n->gen) {
        delete n;
        return t;
    }
    static const bool verbose = std::getenv(RAC_ENV("BRIDGE_VERBOSE")) != nullptr;
    if (t == nullptr || t->gen != n->gen || verbose) {
        std::fprintf(stderr, "[bridge-guard] ranges for level %d (translation %u): %zu pieces\n", g_extra.level != nullptr ? g_extra.level() : 0, n->gen,
                     n->pieces.size());
        if (verbose)
            for (const Piece& p : n->pieces) std::fprintf(stderr, "[bridge-guard]   %-16s %08x..%08x\n", g_names[p.id].c_str(), p.lo, p.hi);
    }
    if (t != nullptr) g_old_tables.push_back(t);
    g_table.store(n, std::memory_order_release);
    return n;
}
#else
const Table* current_table() {
    const uint32_t gen = g_game.generation();
    const Table* t = g_table.load(std::memory_order_acquire);
    if (t != nullptr && t->gen == gen) return t;
    std::lock_guard<std::mutex> lock(g_table_mutex);
    t = g_table.load(std::memory_order_acquire);
    if (t != nullptr && t->gen == gen) return t;
    const Table* n = build_table(gen);
    std::fprintf(stderr, "[bridge-guard] ranges for the overlay in memory (map generation %u): %zu pieces\n", gen, n->pieces.size());
    if (std::getenv(RAC_ENV("BRIDGE_VERBOSE")) != nullptr)
        for (const Piece& p : n->pieces) std::fprintf(stderr, "[bridge-guard]   %-16s %08x..%08x\n", g_names[p.id].c_str(), p.lo, p.hi);
    if (t != nullptr) g_old_tables.push_back(t);
    g_table.store(n, std::memory_order_release);
    return n;
}
#endif

uintptr_t rel_of(uintptr_t a) { return a - g_anchor; }

// ---- the caller: the first function on the stack that is not a memory accessor ----
#if RAC_KNOB_GUARD_FULL
#if defined(RAC_GUARD_UNWIND)
// per thread: a code address's function start, whether that function is a memory accessor, and (an accessor's) how far its
// frame's CFA is above the CFA of the function it was calling at that address (learnt from one unwinding, then the walk past
// the accessors is a few loads: an unwinding per access costs microseconds, and the census sees tens of millions)
struct CallerCache {
    static constexpr size_t N = 1u << 16;
    uintptr_t pc[N] = {};
    uintptr_t fn[N] = {};
    intptr_t delta[N] = {};
    bool acc[N] = {};
    bool delta_known[N] = {};
    bool no_walk[N] = {};
};
thread_local CallerCache* t_cache = nullptr;

size_t cache_slot(uintptr_t pc, bool* accessor) {
    if (t_cache == nullptr) t_cache = new CallerCache;
    const size_t i = ((pc >> 1) ^ (pc >> 17)) & (CallerCache::N - 1);
    if (t_cache->pc[i] != pc) {
        uintptr_t f = reinterpret_cast<uintptr_t>(_Unwind_FindEnclosingFunction(reinterpret_cast<void*>(pc - 1)));
        if (f == 0) f = pc;
        t_cache->pc[i] = pc;
        t_cache->fn[i] = f;
        t_cache->acc[i] = g_accessors.count(f) != 0;
        t_cache->delta_known[i] = false;
        t_cache->no_walk[i] = false;
    }
    *accessor = t_cache->acc[i];
    return i;
}

struct Frames {
    uintptr_t ip[40];
    uintptr_t cfa[40];
    int n;
};

_Unwind_Reason_Code record(struct _Unwind_Context* ctx, void* arg) {
    auto* f = static_cast<Frames*>(arg);
    const uintptr_t ip = _Unwind_GetIP(ctx);
    if (ip == 0 || f->n == 40) return _URC_END_OF_STACK;
    f->ip[f->n] = ip;
    f->cfa[f->n] = _Unwind_GetCFA(ctx);
    ++f->n;
    return _URC_NO_REASON;
}

// (x86-64: a frame's return address is the word below its CFA, so the walk can read it; elsewhere each such access unwinds)
#if defined(__x86_64__)
std::atomic<bool> g_walk_ok{true};
#else
std::atomic<bool> g_walk_ok{false};
#endif

constexpr intptr_t kAdjustUnknown = INTPTR_MIN;
std::atomic<intptr_t> g_cfa_adjust{kAdjustUnknown};

// the accessors' frames from `ra0` up, by an unwinding: the first function past them, and each accessor address's CFA step
uintptr_t caller_by_unwinding(uintptr_t ra0, uintptr_t cfa_slow, uintptr_t fallback) {
    if (g_census != nullptr) __atomic_fetch_add(reinterpret_cast<uint64_t*>(g_census + 0x3f0), 1, __ATOMIC_RELAXED);
    Frames fr{};
    _Unwind_Backtrace(record, &fr);
    int k = 0;
    while (k < fr.n && fr.ip[k] != ra0) ++k;
    if (k == 0 || k >= fr.n) return fallback;
    // (__builtin_dwarf_cfa() is the frame's CFA up to a constant of the compiler's: that constant, learnt here once)
    const intptr_t adjust = static_cast<intptr_t>(fr.cfa[k - 1] - cfa_slow);
    intptr_t known = kAdjustUnknown;
    if (!g_cfa_adjust.compare_exchange_strong(known, adjust) && known != adjust && g_walk_ok.exchange(false))
        std::fprintf(stderr, "[bridge-guard] the walk past the accessors is off: the slow path's frame %zx, the unwinder's %zx\n",
                     static_cast<size_t>(cfa_slow), static_cast<size_t>(fr.cfa[k - 1]));
    for (int j = k; j < fr.n; ++j) {
        bool acc = false;
        const size_t s = cache_slot(fr.ip[j], &acc);
        if (!acc) return t_cache->fn[s];
        t_cache->delta[s] = static_cast<intptr_t>(fr.cfa[j] - fr.cfa[j - 1]);
        t_cache->delta_known[s] = true;
#if defined(__x86_64__)
        uintptr_t slot_word = 0;
        std::memcpy(&slot_word, reinterpret_cast<const void*>(fr.cfa[j] - 8), sizeof slot_word);
        if (j + 1 < fr.n && slot_word != fr.ip[j + 1]) {  // (this address's frame is not one the walk can step over: unwound each time)
            t_cache->delta_known[s] = false;
            t_cache->no_walk[s] = true;
            static std::atomic<int> told{0};
            if (told.fetch_add(1) < 4)
                std::fprintf(stderr, "[bridge-guard] an accessor's frame the walk cannot step over (at anchor%+lld): unwound each time\n",
                             static_cast<long long>(rel_of(fr.ip[j])));
        }
#endif
    }
    return fallback;
}
#endif

// the function an access counts for: the one that called the memory's slow path, or past the memory accessors it went through.
// `cfa` is the memory slow path's own CFA (its return address `ra` is the word below it)
uintptr_t caller_function(const void* ra, const void* cfa) {
    const uintptr_t pc = reinterpret_cast<uintptr_t>(ra);
#if defined(RAC_GUARD_UNWIND)
    bool acc = false;
    size_t s = cache_slot(pc, &acc);
    if (!acc) return t_cache->fn[s];
    const uintptr_t first = t_cache->fn[s];
    const intptr_t adjust = g_cfa_adjust.load(std::memory_order_relaxed);
    if (cfa != nullptr && adjust != kAdjustUnknown && g_walk_ok.load(std::memory_order_relaxed)) {
        uintptr_t at = pc, frame = reinterpret_cast<uintptr_t>(cfa) + static_cast<uintptr_t>(adjust);
        for (int depth = 0; depth < 16; ++depth) {
            if (!t_cache->delta_known[s] || t_cache->no_walk[s]) return caller_by_unwinding(pc, reinterpret_cast<uintptr_t>(cfa), first);
            frame += static_cast<uintptr_t>(t_cache->delta[s]);
            std::memcpy(&at, reinterpret_cast<const void*>(frame - 8), sizeof at);
            s = cache_slot(at, &acc);
            if (!acc) return t_cache->fn[s];
        }
        return first;
    }
    return caller_by_unwinding(pc, reinterpret_cast<uintptr_t>(cfa), first);
#else
    (void)cfa;
    return pc;
#endif
}

#if defined(__linux__) && defined(RAC_GUARD_UNWIND)
// the accessors' copies the program has, from its symbol table (the clones and the instantiations on local types, which no
// address taken here reaches); nothing when the table is not there (a stripped binary)
void accessors_from_symbols() {
    std::FILE* f = std::fopen("/proc/self/exe", "rb");
    if (f == nullptr) return;
    auto read_at = [f](long off, void* dst, size_t n) { return std::fseek(f, off, SEEK_SET) == 0 && std::fread(dst, 1, n, f) == n; };
    Elf64_Ehdr eh;
    std::vector<Elf64_Shdr> sh;
    if (read_at(0, &eh, sizeof eh) && std::memcmp(eh.e_ident, ELFMAG, SELFMAG) == 0 && eh.e_ident[EI_CLASS] == ELFCLASS64 && eh.e_shentsize == sizeof(Elf64_Shdr)) {
        sh.resize(eh.e_shnum);
        if (!read_at(static_cast<long>(eh.e_shoff), sh.data(), sh.size() * sizeof(Elf64_Shdr))) sh.clear();
    }
    for (const Elf64_Shdr& s : sh) {
        if (s.sh_type != SHT_SYMTAB || s.sh_link >= sh.size()) continue;
        std::vector<Elf64_Sym> syms(s.sh_size / sizeof(Elf64_Sym));
        std::vector<char> names(sh[s.sh_link].sh_size + 1, 0);
        if (!read_at(static_cast<long>(s.sh_offset), syms.data(), syms.size() * sizeof(Elf64_Sym)) ||
            !read_at(static_cast<long>(sh[s.sh_link].sh_offset), names.data(), names.size() - 1))
            break;
        uintptr_t bias = 0;
        bool have_bias = false;
        for (const Elf64_Sym& y : syms)
            if (y.st_name < names.size() && std::strcmp(names.data() + y.st_name, g_game.anchor_name) == 0) {
                bias = g_anchor - static_cast<uintptr_t>(y.st_value);
                have_bias = true;
            }
        if (!have_bias) break;
        size_t n = 0;
        for (const Elf64_Sym& y : syms)
            if (ELF64_ST_TYPE(y.st_info) == STT_FUNC && y.st_value != 0 && y.st_name < names.size() && g_game.accessor(names.data() + y.st_name)) {
                g_accessors.insert(static_cast<uintptr_t>(y.st_value) + bias);
                ++n;
            }
        std::fprintf(stderr, "[bridge-guard] %zu memory accessors' copies found in the symbol table\n", n);
        break;
    }
    std::fclose(f);
}
#endif

void collect_accessors() {
    if (g_extra.accessors != nullptr) g_extra.accessors([](const void* f) { g_accessors.insert(reinterpret_cast<uintptr_t>(f)); });
#if defined(__linux__) && defined(RAC_GUARD_UNWIND)
    accessors_from_symbols();
#endif
}
#else
#if defined(RAC_GUARD_LINUX)
// the accessors' starts from the binary's own symbol table (the binary has no dynamic symbols for them)
void accessors_from_symbols() {
    const int fd = ::open("/proc/self/exe", O_RDONLY);
    if (fd < 0) return;
    struct stat st{};
    if (::fstat(fd, &st) != 0) {
        ::close(fd);
        return;
    }
    void* m = ::mmap(nullptr, static_cast<size_t>(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
    ::close(fd);
    if (m == MAP_FAILED) return;
    const auto* base = static_cast<const uint8_t*>(m);
    const auto* eh = reinterpret_cast<const Elf64_Ehdr*>(base);
    const auto* sh = reinterpret_cast<const Elf64_Shdr*>(base + eh->e_shoff);
    uintptr_t bias = 0;
    bool have_bias = false;
    std::vector<std::pair<uintptr_t, std::string>> found;
    for (int i = 0; i < eh->e_shnum; ++i) {
        if (sh[i].sh_type != SHT_SYMTAB) continue;
        const auto* syms = reinterpret_cast<const Elf64_Sym*>(base + sh[i].sh_offset);
        const char* strs = reinterpret_cast<const char*>(base + sh[sh[i].sh_link].sh_offset);
        const size_t n = sh[i].sh_size / sizeof(Elf64_Sym);
        for (size_t k = 0; k < n; ++k) {
            if (ELF64_ST_TYPE(syms[k].st_info) != STT_FUNC || syms[k].st_value == 0) continue;
            const char* nm = strs + syms[k].st_name;
            if (std::strcmp(nm, g_game.anchor_name) == 0) {
                bias = g_anchor - syms[k].st_value;
                have_bias = true;
            } else if (g_game.accessor(nm)) {
                found.emplace_back(syms[k].st_value, nm);
            }
        }
    }
    if (have_bias)
        for (const auto& f : found) g_accessors.insert(f.first + bias);
    ::munmap(m, static_cast<size_t>(st.st_size));
    std::fprintf(stderr, "[bridge-guard] %zu memory accessors named from the symbol table%s\n", g_accessors.size(),
                 have_bias ? "" : " (no anchor symbol: callers by return address)");
}

thread_local std::unordered_map<uintptr_t, std::pair<uintptr_t, bool>>* t_fn_of = nullptr;  // pc -> (its function, accessor)

std::pair<uintptr_t, bool> function_of(uintptr_t pc) {
    if (t_fn_of == nullptr) t_fn_of = new std::unordered_map<uintptr_t, std::pair<uintptr_t, bool>>;
    auto it = t_fn_of->find(pc);
    if (it != t_fn_of->end()) return it->second;
    uintptr_t f = reinterpret_cast<uintptr_t>(_Unwind_FindEnclosingFunction(reinterpret_cast<void*>(pc - 1)));
    if (f == 0) f = pc;
    const std::pair<uintptr_t, bool> r{f, g_accessors.count(f) != 0};
    t_fn_of->emplace(pc, r);
    return r;
}
#endif

uintptr_t caller_function(const void* ra) {
#if defined(RAC_GUARD_LINUX)
    const auto first = function_of(reinterpret_cast<uintptr_t>(ra));
    if (!first.second) return first.first;
    if (g_census != nullptr) __atomic_fetch_add(reinterpret_cast<uint64_t*>(g_census + 0x3f0), 1, __ATOMIC_RELAXED);
    void* bt[40];
    const int n = backtrace(bt, 40);
    int k = 0;
    while (k < n && bt[k] != ra) ++k;
    for (; k < n; ++k) {
        const auto f = function_of(reinterpret_cast<uintptr_t>(bt[k]));
        if (!f.second) return f.first;
    }
    return first.first;
#else
    return reinterpret_cast<uintptr_t>(ra);
#endif
}
#endif  // RAC_KNOB_GUARD_FULL

uint64_t mix(uint64_t k) {
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdull;
    k ^= k >> 33;
    k *= 0xc4ceb9fe1a85ec53ull;
    k ^= k >> 33;
    return k;
}

void census_add(int id, GuardAccess kind, uintptr_t fn) {
    const uint64_t key = (static_cast<uint64_t>(rel_of(fn)) & 0x0000ffffffffffffull) << 16 | static_cast<uint64_t>(id) << 3 |
                         (t_scope > 0 ? 4u : 0u) | static_cast<uint64_t>(kind);
#if RAC_KNOB_GUARD_FULL
    __atomic_fetch_add(reinterpret_cast<uint64_t*>(g_census + 0x3f8), 1, __ATOMIC_RELAXED);  // (every access, the dropped ones too)
    const uint32_t tries = kSlots;
#else
    constexpr uint32_t tries = 64;
#endif
    for (uint32_t i = static_cast<uint32_t>(mix(key)) & (kSlots - 1), n = 0; n < tries; ++n, i = (i + 1) & (kSlots - 1)) {
        uint64_t* slot = g_slots + 2 * i;
        uint64_t k = __atomic_load_n(slot, __ATOMIC_ACQUIRE);
        if (k == 0) {
            uint64_t zero = 0;
            if (__atomic_compare_exchange_n(slot, &zero, key, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) k = key;
            else k = zero;
        }
        if (k == key) {
            __atomic_fetch_add(slot + 1, 1, __ATOMIC_RELAXED);
#if !RAC_KNOB_GUARD_FULL
            __atomic_fetch_add(reinterpret_cast<uint64_t*>(g_census + 0x3f8), 1, __ATOMIC_RELAXED);
#endif
            return;
        }
    }
    __atomic_fetch_add(reinterpret_cast<uint64_t*>(g_census + 0x28), 1, __ATOMIC_RELAXED);
}

void put_u32(uint32_t at, uint32_t v) { std::memcpy(g_census + at, &v, 4); }
void put_u64(uint32_t at, uint64_t v) { std::memcpy(g_census + at, &v, 8); }
void put_str(uint32_t at, uint32_t n, const std::string& s) { std::memcpy(g_census + at, s.c_str(), std::min<size_t>(s.size(), n - 1)); }

#if RAC_KNOB_GUARD_FULL
// a derived piece's range by its name (the table's lock held): made the first time, its name added to the census file's header;
// past the header's room, the table's own range
int derived_name_id(const std::string& name, int table_id) {
    for (size_t i = 0; i < g_names.size(); ++i)
        if (g_names[i] == name) return static_cast<int>(i);
    if (g_names.size() >= g_names.capacity() || g_names.size() >= static_cast<size_t>(kMaxRanges) || g_names.size() >= 8191) {
        static int warned = 0;
        if (warned++ < 4) std::fprintf(stderr, "[bridge-guard] no room for the range %s: counted as %s\n", name.c_str(), g_names[table_id].c_str());
        return table_id;
    }
    g_names.push_back(name);  // (no reallocation: reserved, other threads may read the names)
    const auto id = static_cast<uint32_t>(g_names.size() - 1);
    if (g_census != nullptr && g_mode == Mode::Census) {
        put_str(0x400 + id * 48, 48, name);
        put_u32(0x18, id + 1);
    }
    return static_cast<int>(id);
}
#endif

#if RAC_KNOB_GUARD_FULL && (defined(_WIN32) || defined(__WIIU__))
void census_write_at_exit() {  // (no shared file mapping here: the table is written at a normal exit only)
    if (std::FILE* f = std::fopen(g_census_path.c_str(), "wb")) {
        std::fwrite(g_census, 1, kHeaderBytes + static_cast<size_t>(kSlots) * 8 * g_slot_words, f);
        std::fclose(f);
    }
}
#endif

bool census_open() {
#if RAC_KNOB_GUARD_FULL
    const size_t bytes = kHeaderBytes + static_cast<size_t>(kSlots) * 8 * g_slot_words;
#else
    const size_t bytes = kHeaderBytes + static_cast<size_t>(kSlots) * 16;
#endif
#if defined(RAC_GUARD_LINUX) || (RAC_KNOB_GUARD_FULL && !defined(_WIN32) && !defined(__WIIU__))
    const int fd = ::open(g_census_path.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || ::ftruncate(fd, static_cast<off_t>(bytes)) != 0) {
        if (fd >= 0) ::close(fd);
        return false;
    }
    void* m = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    ::close(fd);
    if (m == MAP_FAILED) return false;
    g_census = static_cast<uint8_t*>(m);
#elif RAC_KNOB_GUARD_FULL
    g_census = static_cast<uint8_t*>(std::calloc(bytes, 1));
    if (g_census == nullptr) return false;
    std::atexit(census_write_at_exit);
#else
    return false;  // (the census needs a file mapped into memory: Linux only for now)
#endif
    g_slots = reinterpret_cast<uint64_t*>(g_census + kHeaderBytes);
#if RAC_KNOB_GUARD_FULL
    const bool own = g_mode == Mode::Game;
    std::memcpy(g_census, own ? g_extra.mode->magic : "R1BGUARD", 8);
    put_u32(0x08, 0x01020304u);
    put_u32(0x0c, own ? g_extra.mode->version : 1);
#else
    std::memcpy(g_census, "R1BGUARD", 8);
    put_u32(0x08, 0x01020304u);
    put_u32(0x0c, 1);
#endif
    put_u32(0x10, kHeaderBytes);
    put_u32(0x14, kSlots);
    put_u32(0x18, static_cast<uint32_t>(g_names.size()));
    put_u32(0x1c, 0);
    put_u64(0x20, g_anchor);
    put_u64(0x28, 0);
    put_str(0x30, 64, g_game.anchor_name);
    std::string exe;
    try {
        exe = platform::executable_path().string();
    } catch (...) {
    }
    put_str(0x70, 512, exe);
    put_str(0x270, 256, g_ranges_arg);
    for (size_t i = 0; i < g_names.size(); ++i) put_str(static_cast<uint32_t>(0x400 + i * 48), 48, g_names[i]);
    return true;
}

#if RAC_KNOB_GUARD_FULL
[[noreturn]] void trap(uint32_t addr, uint32_t size, GuardAccess kind, int id, const void* ra, const void* cfa) {
#define RAC_GUARD_CALLER() caller_function(ra, cfa)
#else
[[noreturn]] void trap(uint32_t addr, uint32_t size, GuardAccess kind, int id, const void* ra) {
#define RAC_GUARD_CALLER() caller_function(ra)
#endif
    static const char* const kinds[] = {"?", "read", "write", "pointer"};
    std::fprintf(stderr,
                 "[bridge-guard] TRAP: %s of %u bytes at %08x, range %s, by the function at anchor%+lld (return address anchor%+lld; "
                 "tools/bridge/guard_report.py trap <this log> names them)\n",
                 kinds[static_cast<int>(kind)], size, addr, g_names[id].c_str(), static_cast<long long>(rel_of(RAC_GUARD_CALLER())),
                 static_cast<long long>(rel_of(reinterpret_cast<uintptr_t>(ra))));
    std::fprintf(stderr, "[bridge-guard] anchor %s at %p\n", g_game.anchor_name, reinterpret_cast<void*>(g_anchor));
    std::fflush(stderr);
    platform::print_backtrace(32);
    std::abort();
}

#if RAC_KNOB_GUARD_FULL
// BRIDGE_GUARD=<the game's own mode>[:<file>]
bool game_mode_init(const std::string& path) {
    const GuardMode& m = *g_extra.mode;
    g_mode = Mode::Game;
    g_census_path = path;
    g_ranges_arg = m.name;
    kSlots = m.slots;
    g_slot_words = m.slot_words;
    for (int i = 0; i < m.name_count; ++i) g_names.push_back(m.names[i]);
    g_anchor = reinterpret_cast<uintptr_t>(g_game.anchor);
    collect_accessors();
    if (!census_open()) {
        std::fprintf(stderr, "[bridge-guard] the %s file %s cannot be made: the guard is off\n", m.file_kind, path.c_str());
        g_mode = Mode::Off;
        return false;
    }
    m.started(g_census, g_slots, path.c_str());
    return true;
}
#endif

}  // namespace

#if RAC_KNOB_GUARD_FULL
void guard_access(uint32_t addr, uint32_t size, GuardAccess kind, const void* caller, const void* cfa) {
    if (t_in_guard || g_mode == Mode::Off) return;
    if (g_mode == Mode::Game) {
        if (!g_extra.mode->wants(addr)) return;
        t_in_guard = true;
        g_extra.mode->access(addr, size, kind, caller, cfa);
        t_in_guard = false;
        return;
    }
    t_in_guard = true;  // (the guard's own reads of the memory, and the translation's, are not seen)
    if (g_has_derived && ++t_count % kRefreshEvery == 0) g_dirty.store(true, std::memory_order_relaxed);
    const Table* t = current_table();
    const uint32_t end = addr + std::max<uint32_t>(size, 1);
    const auto& ps = t->pieces;
    auto it = std::partition_point(ps.begin(), ps.end(), [addr](const Piece& p) { return p.hi <= addr; });
    int last = -1;
    for (; it != ps.end() && it->lo < end; ++it) {
        if (it->id == last) continue;
        last = it->id;
        if (g_mode == Mode::Trap) {
            if (t_scope == 0 && !lent_now(addr, size)) trap(addr, size, kind, it->id, caller, cfa);
        } else {
            census_add(it->id, kind, caller_function(caller, cfa));
        }
    }
    if (kind != GuardAccess::Read)
        for (const GuardRange& s : t->sources)
            if (addr < s.hi && s.lo < end) {
                g_dirty.store(true, std::memory_order_relaxed);
                break;
            }
    t_in_guard = false;
}

uint64_t guard_caller(const void* caller, const void* cfa) { return static_cast<uint64_t>(rel_of(caller_function(caller, cfa))) & 0x0000ffffffffffffull; }

void guard_lent(GuardLentFn fn) {
    for (GuardLentFn& f : g_lent) {
        if (f == fn) return;
        if (f == nullptr) {
            f = fn;
            return;
        }
    }
    std::fprintf(stderr, "[bridge-guard] more than %zu lent-word answers registered: one left out\n", sizeof g_lent / sizeof g_lent[0]);
}

bool guard_init(const GuardGame& game, const GuardExtra& extra) {
    g_extra = extra;
    g_names.reserve(static_cast<size_t>(kMaxRanges));  // (derive_named's names added later: never moved)
    return guard_init(game);
}
#else
void guard_access(uint32_t addr, uint32_t size, GuardAccess kind, const void* caller, const void* /*cfa*/) {
    if (t_in_guard || g_mode == Mode::Off) return;
    t_in_guard = true;  // (the translation's own lookups are not seen)
    const Table* t = current_table();
    const uint32_t end = addr + std::max<uint32_t>(size, 1);
    const auto& ps = t->pieces;
    auto it = std::partition_point(ps.begin(), ps.end(), [addr](const Piece& p) { return p.hi <= addr; });
    int last = -1;
    for (; it != ps.end() && it->lo < end; ++it) {
        if (it->id == last) continue;
        last = it->id;
        if (g_mode == Mode::Trap) {
            if (t_scope == 0) trap(addr, size, kind, it->id, caller);
        } else {
            census_add(it->id, kind, caller_function(caller));
        }
    }
    t_in_guard = false;
}
#endif

bool guard_init(const GuardGame& game) {
    g_game = game;
    const char* e = std::getenv(RAC_ENV("BRIDGE_GUARD"));
    if (e == nullptr || *e == 0 || std::strcmp(e, "0") == 0 || std::strcmp(e, "off") == 0) return false;
    const std::string arg = e;
    if (arg == "trap") {
        g_mode = Mode::Trap;
    } else if (arg.rfind("census", 0) == 0 && (arg.size() == 6 || arg[6] == ':')) {
        g_mode = Mode::Census;
        g_census_path = arg.size() > 7 ? arg.substr(7) : "bridge_census.bin";
#if RAC_KNOB_GUARD_FULL
    } else if (g_extra.mode != nullptr && (arg == g_extra.mode->name || arg.rfind(std::string(g_extra.mode->name) + ":", 0) == 0)) {
        const size_t n = std::strlen(g_extra.mode->name) + 1;
        return game_mode_init(arg.size() > n ? arg.substr(n) : g_extra.mode->default_file);
    } else {
        std::fprintf(stderr, "[bridge-guard] " RAC_ENV("BRIDGE_GUARD") "=%s: census[:<file>], %s%sor trap expected; the guard is off\n", e,
                     g_extra.mode != nullptr ? g_extra.mode->name : "", g_extra.mode != nullptr ? "[:<file>] " : "");
#else
    } else {
        std::fprintf(stderr, "[bridge-guard] " RAC_ENV("BRIDGE_GUARD") "=%s not understood (census[:<file>] or trap): the guard is off\n", e);
#endif
        return false;
    }
    const char* r = std::getenv(RAC_ENV("BRIDGE_RANGES"));
    g_ranges_arg = r != nullptr && *r != 0 ? r : g_game.default_ranges;
    bool ok = true;
    if (std::ifstream f(g_ranges_arg); f) {
        std::stringstream text;
        text << f.rdbuf();
        ok = parse_ranges(text.str(), g_ranges_arg);
    } else {
        std::stringstream sets(g_ranges_arg);
        std::string name;
        while (ok && std::getline(sets, name, ',')) {
            const std::string text = g_game.set(name);
            if (text.empty()) {
#if RAC_KNOB_GUARD_FULL
                std::fprintf(stderr, "[bridge-guard] " RAC_ENV("BRIDGE_RANGES") ": %s is neither a file nor a set (%s)\n", name.c_str(), g_game.set_names);
#else
                std::fprintf(stderr, "[bridge-guard] no file and no built-in set named %s (%s)\n", name.c_str(), g_game.set_names);
#endif
                ok = false;
            } else {
                ok = parse_ranges(text, name);
            }
        }
    }
    if (!ok || g_specs.empty() || g_names.size() > static_cast<size_t>(kMaxRanges) || g_names.size() > 8191) {
        std::fprintf(stderr, "[bridge-guard] no usable ranges: the guard is off\n");
        g_mode = Mode::Off;
        return false;
    }
    g_anchor = reinterpret_cast<uintptr_t>(g_game.anchor);
#if RAC_KNOB_GUARD_FULL
    collect_accessors();
#elif defined(RAC_GUARD_LINUX)
    accessors_from_symbols();
#endif
    if (g_mode == Mode::Census && !census_open()) {
        std::fprintf(stderr, "[bridge-guard] the census file %s cannot be made: the guard is off\n", g_census_path.c_str());
        g_mode = Mode::Off;
        return false;
    }
    std::fprintf(stderr, "[bridge-guard] %s, %zu ranges (%s)%s%s: the inline memory accessors are off (slow)\n", g_mode == Mode::Trap ? "trap" : "census",
                 g_names.size(), g_ranges_arg.c_str(), g_mode == Mode::Census ? ", census in " : "", g_mode == Mode::Census ? g_census_path.c_str() : "");
    return true;
}

bool guard_on() { return g_mode != Mode::Off; }

BridgeScope::BridgeScope() { ++t_scope; }
BridgeScope::~BridgeScope() { --t_scope; }

}  // namespace rac::verify
