// The report: what it says, in which order, without the user's name. See crash.h.
#include "internal.h"

#include <rac/core/env.h>
#include <rac/platform/platform.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <fstream>
#include <iterator>
#include <system_error>
#include <typeinfo>
#include <thread>

namespace rac::crash {
namespace detail {

bool g_message = false;
char g_shown[2] = "1";
const char* g_program = "";

namespace {

constexpr int kKept = 20;  // (reports; the older ones are deleted when a new one is finished)
constexpr const char* kSuffix = ".txt";

struct State {
    char title[128] = {};
    char version[64] = {};
    char program[128] = {};
    char switches[1024] = {};       // (the names of the game's environment variables that are set)
    char path[2048] = {};           // the report's, UTF-8: <dir>/<game>-crash-YYYYMMDD-HHMMSS.txt, its digits put in at the crash
    std::size_t digits = 0;         // (their place)
    std::int64_t zone = 0;          // (local time minus UTC, seconds)
    std::int64_t started = 0;
    void (*on_crash)() = nullptr;
    char fields[static_cast<int>(Field::kCount)][128] = {};
    std::atomic<int> level{-1};
    char reason[512] = {};
    std::atomic<bool> closing{false};
    bool opened = false;  // the report is a file
    std::atomic<bool> handed{false};
} g;

void copy(char* to, std::size_t cap, const char* from) {
    std::size_t n = from != nullptr ? std::strlen(from) : 0;
    if (n >= cap) {
        n = cap - 1;
        while (n > 0 && (static_cast<unsigned char>(from[n]) & 0xc0) == 0x80) --n;  // (not in the middle of a character)
    }
    std::memmove(to, from != nullptr ? from : "", n);
    to[n] = 0;
}

std::string utf8(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
std::filesystem::path from_utf8(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

struct Date {
    int y, mo, d, h, mi, s;
};
// (gmtime takes a lock in some C libraries: the civil date by hand)
Date date(std::int64_t t) {
    std::int64_t days = t / 86400, rest = t % 86400;
    if (rest < 0) rest += 86400, --days;
    days += 719468;
    const std::int64_t era = days / 146097, doe = days - era * 146097;
    const std::int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const std::int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    const int mo = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
    return {static_cast<int>(yoe + era * 400 + (mo <= 2 ? 1 : 0)), mo, static_cast<int>(doy - (153 * mp + 2) / 5 + 1),
            static_cast<int>(rest / 3600), static_cast<int>(rest / 60 % 60), static_cast<int>(rest % 60)};
}

void path_at(std::int64_t now) {
    const Date t = date(now + g.zone);
    char* p = g.path + g.digits;
    const auto put = [&p](int v, int n) {
        for (int i = n - 1; i >= 0; --i, v /= 10) p[i] = static_cast<char>('0' + v % 10);
        p += n;
    };
    put(t.y, 4), put(t.mo, 2), put(t.d, 2);
    ++p;
    put(t.h, 2), put(t.mi, 2), put(t.s, 2);
}

bool slash(char c) { return c == '/' || c == '\\'; }
bool same(char a, char b) {
    if (slash(a) && slash(b)) return true;
#if defined(_WIN32) || defined(__APPLE__)  // (file names in any case)
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    return lower(a) == lower(b);
#else
    return a == b;
#endif
}
std::size_t starts(const char* s, const char* with) {  // (the length of `with`, 0: no)
    std::size_t n = 0;
    for (; with[n] != 0; ++n)
        if (s[n] == 0 || !same(s[n], with[n])) return 0;
    return n;
}
bool part_end(char c) { return c == 0 || slash(c) || c == '"' || c == '\'' || c == ':' || c == ',' || c == ')' || c == ';' || c == '\n'; }

constexpr int kHomes = 4;
char g_homes[kHomes][512];
int g_n_homes = 0;
char g_user[128];

// (the call stack's lines hold the program's offsets: "  #3 rac2-native+0x12ab")
const char* last_part(const char* path) {
    const char* p = path;
    for (const char* s = path; *s != 0; ++s)
        if (slash(*s)) p = s + 1;
    return p;
}

// ---- in the process that shows the message ----

// What the crashed process left out: the graphics driver, when the game had named the card alone, and the names of the program's
// functions beside its frames
void complete(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::vector<std::string> lines;
    for (std::string l; std::getline(in, l);) lines.push_back(l);
    in.close();
    bool any = false;
    const auto line = [&lines](const char* head) { return std::find_if(lines.begin(), lines.end(), [head](const std::string& l) { return l.rfind(head, 0) == 0; }); };
    if (const auto driver = line("Driver: not known"), card = line("Graphics card: "); driver != lines.end() && card != lines.end())
        if (const std::string v = os_driver(card->substr(std::strlen("Graphics card: "))); !v.empty()) *driver = "Driver: " + v, any = true;
    const std::string mark = " " + std::string(g_program) + "+0x";
    std::vector<std::uint64_t> at;
    std::vector<std::size_t> of;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::size_t m = lines[i].find(mark);
        if (lines[i].rfind("  #", 0) != 0 || m == std::string::npos) continue;
        // (a frame but the first holds the place the call returns to: the call is before it)
        const std::uint64_t v = std::strtoull(lines[i].c_str() + m + mark.size(), nullptr, 16);
        at.push_back(v - (lines[i].rfind("  #0 ", 0) == 0 || v == 0 ? 0 : 1));
        of.push_back(i);
    }
    const std::vector<Symbol> names = at.empty() ? std::vector<Symbol>() : symbols(platform::executable_path(), at);
    for (std::size_t i = 0; i < at.size() && i < names.size(); ++i) {
        if (names[i].name.empty()) continue;
        std::string n = names[i].name.substr(0, 300);
        char off[32];
        std::snprintf(off, sizeof off, " + 0x%llx", static_cast<unsigned long long>(at[i] - names[i].offset));
        lines[of[i]] += "  " + n + off;
        any = true;
    }
    if (!any) return;
    std::string out;
    for (const std::string& l : lines) out += l + "\n";
    // (Windows: refused while another program, an antivirus say, reads the file)
    for (int i = 0; i < 20 && !platform::write_file_replace(file, out); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
}

// The newest reports kept, the others deleted: only the files with this module's own names
void prune(const std::filesystem::path& file) {
    const std::string name = utf8(file.filename()), head = name.substr(0, name.size() - std::strlen("YYYYMMDD-HHMMSS.txt"));
    std::vector<std::filesystem::path> all;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(file.parent_path(), ec), end; !ec && it != end; it.increment(ec)) {
        const std::string n = utf8(it->path().filename());
        if (n.size() != name.size() || n.rfind(head, 0) != 0 || n.substr(n.size() - 4) != kSuffix) continue;
        bool ours = true;
        for (std::size_t i = head.size(); i < n.size() - 4; ++i) ours = ours && (i == head.size() + 8 ? n[i] == '-' : n[i] >= '0' && n[i] <= '9');
        if (ours) all.push_back(it->path());
    }
    std::sort(all.begin(), all.end());
    for (std::size_t i = 0; i + kKept < all.size(); ++i) std::filesystem::remove(all[i], ec);
}

[[noreturn]] void on_terminate() {
    if (const std::exception_ptr e = std::current_exception(); e != nullptr) {
        char b[400];
        try {
            std::rethrow_exception(e);
        } catch (const std::exception& x) {
            std::snprintf(b, sizeof b, "an exception nobody caught (%s: %s)", typeid(x).name(), x.what());
        } catch (...) {
            std::snprintf(b, sizeof b, "an exception nobody caught (not a std::exception)");
        }
        reason(b);
    } else if (g.reason[0] == 0) {
        reason("std::terminate called");
    }
    std::abort();
}

}  // namespace

// ---- a line ----

Line& Line::text(const char* s) {
    while (*s != 0 && n_ + 1 < sizeof b_) {
        const unsigned char c = static_cast<unsigned char>(*s++);
        b_[n_++] = c < 0x20 ? ' ' : static_cast<char>(c);  // (one line, whatever an error's text holds)
    }
    return *this;
}
Line& Line::dec(std::int64_t v) {
    char d[24];
    int i = 23;
    d[i] = 0;
    std::uint64_t u = v < 0 ? 0 - static_cast<std::uint64_t>(v) : static_cast<std::uint64_t>(v);
    do d[--i] = static_cast<char>('0' + u % 10);
    while ((u /= 10) != 0);
    if (v < 0) d[--i] = '-';
    return text(d + i);
}
Line& Line::hex(std::uint64_t v) {
    char d[20];
    int i = 19;
    d[i] = 0;
    do d[--i] = "0123456789abcdef"[v & 15];
    while ((v >>= 4) != 0);
    return text("0x").text(d + i);
}
Line& Line::two(int v) {
    const char d[3] = {static_cast<char>('0' + v / 10 % 10), static_cast<char>('0' + v % 10), 0};
    return text(d);
}
void Line::end() {
    char out[sizeof b_ + 256];
    b_[n_] = 0;
    scrub(b_, out, sizeof out - 1);
    const std::size_t n = std::strlen(out);
    out[n] = '\n';
    os_write(out, n + 1);
    n_ = 0;
}

void scrub_setup(const char* const* homes, int n_homes, const char* user) {
    g_n_homes = 0;
    for (int i = 0; i < n_homes && g_n_homes < kHomes; ++i) {
        if (homes[i] == nullptr) continue;
        copy(g_homes[g_n_homes], sizeof g_homes[0], homes[i]);
        std::size_t n = std::strlen(g_homes[g_n_homes]);
        while (n > 0 && slash(g_homes[g_n_homes][n - 1])) g_homes[g_n_homes][--n] = 0;
        if (n > 1) ++g_n_homes;  // ("/" is nobody's)
    }
    copy(g_user, sizeof g_user, user);
}

void scrub(const char* in, char* out, std::size_t cap) {
    // (the folders that hold the users' own: what follows is a name, this user's or another's)
    static const char* const kUsers[] = {"/home/", "/Users/", "/media/"};
    std::size_t n = 0;
    const auto put = [&](const char* s, std::size_t len) {
        for (std::size_t i = 0; i < len && n + 1 < cap; ++i) out[n++] = s[i];
    };
    for (const char* s = in; *s != 0;) {
        std::size_t k = 0;
        for (int i = 0; i < g_n_homes && k == 0; ++i)
            if ((k = starts(s, g_homes[i])) != 0 && !part_end(s[k])) k = 0;
        if (k != 0) {
            put("~", 1);
            s += k;
            continue;
        }
        if (slash(*s)) {
            for (const char* u : kUsers)
                if ((k = starts(s, u)) != 0) break;
            if (k != 0 && !part_end(s[k])) {
                put(s, k);
                put("<user>", 6);
                for (s += k; !part_end(*s);) ++s;
                continue;
            }
            if (g_user[0] != 0 && (k = starts(s + 1, g_user)) != 0 && part_end(s[1 + k])) {
                put(s, 1);
                put("<user>", 6);
                s += 1 + k;
                continue;
            }
        }
        put(s++, 1);
    }
    out[n] = 0;
}

void frame_line(int index, std::uint64_t address, const char* module, std::uint64_t offset, const char* symbol) {
    Line l;
    l.text("  #").dec(index).text(" ");
    if (module == nullptr || *module == 0) l.hex(address);
    else l.text(last_part(module)).text("+").hex(offset);
    if (symbol != nullptr && *symbol != 0) l.text("  ").text(symbol);
    l.end();
}

void write_report(const Cause& c, void (*stack)()) {
    if (c.what != nullptr && !g.closing.load()) run_crashed();  // (first: the report may not come to its end)
    const std::int64_t now = os_now();
    path_at(now);
    g.opened = os_open_report(g.path);
    Line l;
    l.text("[fatal] ").text(g.title).text(" ").text(g.version).text(g.closing.load() ? ": a crash while closing" : ": the game stopped").end();
    l.text("What: ");
    if (g.reason[0] != 0) l.text(g.reason).text(c.what != nullptr ? ", " : "");
    if (c.what != nullptr) l.text(c.what);
    if (c.code != 0) l.text(" (").hex(c.code).text(")");
    if (c.has_address) l.text(" at address ").hex(c.address);
    l.end();
    const Date t = date(now + g.zone);
    l.text("When: ").dec(t.y).text("-").two(t.mo).text("-").two(t.d).text(" ").two(t.h).text(":").two(t.mi).text(":").two(t.s);
    l.text(", after ").dec((now - g.started) / 60).text(" min ").dec((now - g.started) % 60).text(" s").end();
    l.text("Game: ").text(RAC_GAME_NAME).text(" ").text(g.version).text(", rac-engine ").text(RAC_ENGINE_VERSION).end();
#if defined(__VERSION__) && !defined(__clang__)
    l.text("Built with: GCC ").text(__VERSION__).end();  // (the players build the games: their compiler)
#elif defined(__VERSION__)
    l.text("Built with: ").text(__VERSION__).end();
#endif
    static const char* const kNames[] = {"Renderer: ", "Graphics card: ", "Driver: ", "Disc: ", "State: "};
    static_assert(std::size(kNames) == static_cast<std::size_t>(Field::kCount));
    for (std::size_t i = 0; i < std::size(kNames); ++i)
        l.text(kNames[i]).text(g.fields[i][0] != 0 ? g.fields[i] : "not known").end();
    l.text("Level: ");
    if (const int level = g.level.load(); level >= 0) l.dec(level).end();
    else l.text("none").end();
    os_facts_write();
    if (const std::uint64_t m = os_memory(); m != 0) l.text("Memory used: ").dec(static_cast<std::int64_t>(m >> 20)).text(" MB").end();
    if (g.switches[0] != 0) l.text("Switches set: ").text(g.switches).end();
    char name[64] = {};
    os_thread_name(name, sizeof name);
    l.text("Thread: ").text(name).text(" (").dec(static_cast<std::int64_t>(os_thread_id())).text(")").end();
    if (c.what != nullptr && g.on_crash != nullptr) g.on_crash();
    stack();
}

void hand_over() {
    if (g.handed.exchange(true)) return;
    Line l;
    l.text("End of the report.").end();
    os_close_report();
    if (!g_message) g_shown[0] = '0';
    l.text("[fatal] the report: ").text(g.path).end();  // (stderr alone: the file is closed)
    const bool started = os_spawn(g.path);
    // (a launcher reads this one: it has nothing to add to the game's own window)
    if (g_shown[0] != '0' && g.opened && started) l.text("[fatal] the message: in a window of the game's own").end();
}

}  // namespace detail

using namespace detail;

bool start(const Options& o) {
    copy(g.title, sizeof g.title, o.title);
    copy(g.version, sizeof g.version, o.version);
    copy(g.program, sizeof g.program, utf8(platform::executable_path().filename()).c_str());
    g_program = g.program;
    const char* say = std::getenv(RAC_ENV("CRASH_MESSAGE"));
    g_message = o.message && (say == nullptr || std::strcmp(say, "0") != 0) && message_possible();

    if (const char* f = std::getenv(RAC_ENV("CRASH_FILE")); f != nullptr && *f != 0) {  // (started by os_spawn)
        std::error_code ec;
#if defined(_WIN32)
        const std::filesystem::path file(_wgetenv(L"" RAC_ENV("CRASH_FILE")));
#else
        const std::filesystem::path file = f;
#endif
        platform::unset_environment(RAC_ENV("CRASH_FILE"));  // (not for what this process starts: a file manager, a game from it)
        if (file.extension() == kSuffix && std::filesystem::is_regular_file(file, ec)) {
            complete(file);
            prune(file);
            const char* shown = std::getenv(RAC_ENV("CRASH_SHOWN"));  // (the crashed process's own choice: Options::message, closing)
            if (shown != nullptr && *shown != 0 && *shown != '0') {
                const bool lost = *shown == '2';
                platform::unset_environment(RAC_ENV("CRASH_SHOWN"));
                const std::string language = platform::system_language();
                message_show(g.title, message_text(language, g.title, utf8(file), o.report_url, lost), file, language);
            }
        }
        return true;
    }

    g.on_crash = o.on_crash;
    g.started = os_now();
    {
        std::tm local{}, utc{};
        const std::time_t t = static_cast<std::time_t>(g.started);
        if (platform::local_time(t, &local) && platform::utc_time(t, &utc)) {
            const std::int64_t day = local.tm_year != utc.tm_year ? (local.tm_year > utc.tm_year ? 1 : -1) : local.tm_yday - utc.tm_yday;
            g.zone = ((day * 24 + local.tm_hour - utc.tm_hour) * 60 + local.tm_min - utc.tm_min) * 60;
        }
    }
    std::string names;
    for (const std::string& n : platform::environment_names(RAC_GAME_ENV_PREFIX)) names += (names.empty() ? "" : " ") + n;
    copy(g.switches, sizeof g.switches, names.c_str());

    std::filesystem::path dir;
    if (const char* d = std::getenv(RAC_ENV("CRASH_DIR")); d != nullptr && *d != 0) dir = d;
    else dir = platform::data_dir() / "crash-reports";
    std::error_code ec;
    if (const std::filesystem::path full = std::filesystem::absolute(dir, ec); !ec) dir = full;  // (the game may change its folder)
    std::string path = utf8(dir / (RAC_GAME_NAME "-crash-"));
    if (path.size() + 32 > sizeof g.path) path = RAC_GAME_NAME "-crash-";
    copy(g.path, sizeof g.path, (path + "00000000-000000" + kSuffix).c_str());
    g.digits = path.size();
    os_facts();
    os_install();
    if (const char* t = std::getenv(RAC_ENV("CRASH_TEST")); t != nullptr && std::atof(t) > 0)  // (testing: to see the message over the real game)
        std::thread([s = std::atof(t)] {
            std::this_thread::sleep_for(std::chrono::duration<double>(s));
            volatile std::uintptr_t nowhere = 0x10;
            *reinterpret_cast<volatile int*>(nowhere) = 0;
        }).detach();
    return false;
}

void set(Field f, const char* text) {
    // (read by a crash at any moment: the last byte is always 0, so a text half written is at worst a mix of the two)
    // (without the user's name before it is cut: a home folder cut short is not known for one any more)
    if (f >= Field::kCount) return;
    char clean[1024];
    detail::scrub(text != nullptr ? text : "", clean, sizeof clean);
    copy(g.fields[static_cast<int>(f)], sizeof g.fields[0], clean);
}
void set_level(int level) { g.level.store(level, std::memory_order_relaxed); }
void reason(const char* text) { copy(g.reason, sizeof g.reason, text); }
void device_lost(const char* where) {
    g_shown[0] = '2';
    reason((std::string("the graphics driver stopped the graphics card, at ") + where).c_str());
    std::abort();
}

void closing() {
    g.closing.store(true);
    g_message = false;
    run_closed();
}

std::filesystem::path report(const char* why) {
    if (g.digits == 0) return {};
    char kept[sizeof g.reason];
    std::memcpy(kept, g.reason, sizeof kept);
    reason(why);
    write_report({}, os_stack_here);
    std::memcpy(g.reason, kept, sizeof kept);
    Line l;
    l.text("End of the report.").end();
    os_close_report();
    const std::filesystem::path file = from_utf8(g.path);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) return {};
    complete(file);
    prune(file);
    return file;
}

namespace detail {
// (os_install's: the C++ runtime's own end, the same on every system)
void install_terminate();
void install_terminate() { std::set_terminate(on_terminate); }
}  // namespace detail

}  // namespace rac::crash
