// rac::crash: this program crashes on purpose, in a process of its own for each way, and its report is read. CMakeLists.txt says how to run it.
#include <rac/crash/crash.h>
#include <rac/platform/platform.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <functional>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi.h>
#else
#include <sys/wait.h>
#endif

namespace fs = std::filesystem;

#define NOINLINE __attribute__((noinline))

// ---- the crashes ----

namespace game {

volatile int g_sink = 0;
int* volatile g_null = nullptr;
void (*volatile g_no_code)() = nullptr;

NOINLINE void read_nothing() { g_sink = g_sink + g_null[4]; }
NOINLINE void write_nothing() { g_null[4] = 1; }
NOINLINE void call_nothing() {
    g_no_code();
    g_sink = g_sink + 1;
}
NOINLINE int run_out(int n) {
    volatile char room[1000];
    if (n < 0) return 0;  // (never: the stack ends first)
    room[n % 1000] = static_cast<char>(n);
    return run_out(n + 1) + room[(n + 1) % 1000];
}
NOINLINE void divide() { g_sink = 7 / g_sink; }
NOINLINE void throw_it() { throw std::runtime_error("no such level: " + std::string(std::getenv("RAC1_TEST_HOME")) + "/levels/99.bin"); }
NOINLINE void run_out_of_memory() { throw std::bad_alloc(); }
NOINLINE void lose_the_card() { rac::crash::device_lost("vkQueueSubmit"); }
NOINLINE void give_up() {
    rac::crash::reason("no function at 0x00123456");
    std::abort();
}
#if !defined(_WIN32)
NOINLINE void lose_the_stack() {  // (the report's own walk faults: the stack pointer is nowhere)
#if defined(__x86_64__)
    __asm__ volatile("mov $0x10, %rsp\n mov $0x10, %rbp\n mov 0, %rax");
#else
    read_nothing();
#endif
}
#endif

// A game that saves all the time, and crashes in the middle of it
NOINLINE void crash_while_saving(const fs::path& save) {
    std::atomic<int> saved{0};
    std::thread t([&] {
        for (int i = 0;; ++i) {
            const std::string text(3u << 20, static_cast<char>('a' + i % 26));
            if (rac::platform::write_file_replace(save, text)) ++saved;
        }
    });
    while (saved < 3) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::microseconds(1500));
    read_nothing();
    t.join();
}

void end_now() {  // (with no word to anybody)
#if defined(_WIN32)
    TerminateProcess(GetCurrentProcess(), 9);
#else
    raise(SIGKILL);
#endif
}

// A run that is noted (last_run): how the one before ended is its exit code, 10 + LastRun, unless it ends in its own way
int run_noted(const std::string& how) {
    const int last = 10 + static_cast<int>(rac::crash::last_run());
    std::ofstream(std::getenv("RAC1_TEST_LAST")) << last;
    if (how == "crash") read_nothing();
    if (how == "cut") end_now();
    if (how == "closing-crash") rac::crash::closing(), read_nothing();
    if (how == "closing-cut") rac::crash::closing(), end_now();
    if (how == "asking-crash") rac::crash::asking(true), read_nothing();
    if (how == "asking-cut") rac::crash::asking(true), end_now();
    if (how == "asked-cut") rac::crash::asking(true), rac::crash::asking(false), end_now();
    if (how == "left") rac::crash::not_answered(static_cast<rac::crash::LastRun>(last - 10));
#if !defined(_WIN32)
    for (const auto& [name, sig] : {std::pair{"term", SIGTERM}, {"int", SIGINT}, {"hup", SIGHUP}, {"killed", SIGKILL}})
        if (how == name) raise(sig);
#endif
    if (how == "exit") std::exit(last);
    if (how == "two") {  // (another window of the game, started and ended while this one runs)
        const std::string exe = rac::platform::executable_path().string();
#if defined(_WIN32)
        return std::system(("\"\"" + exe + "\" run-nothing 2> NUL\"").c_str());
#else
        return WEXITSTATUS(std::system(("exec '" + exe + "' run-nothing").c_str()));
#endif
    }
    return last;
}

int play(const std::string& how) {
    if (how == "read") read_nothing();
    else if (how == "write") write_nothing();
    else if (how == "call") call_nothing();
    else if (how == "overflow") g_sink = run_out(0);
    else if (how == "divide") divide();
    else if (how == "throw") throw_it();
    else if (how == "memory") run_out_of_memory();
    else if (how == "abort") give_up();
    else if (how == "device") lose_the_card();
    else if (how == "thread") std::thread([] {
        rac::platform::set_thread_name("game");
        read_nothing();
    }).join();
    else if (how == "thread-overflow") std::thread([] {
        rac::crash::thread_start();
        g_sink = run_out(0);
    }).join();
    else if (how == "coroutine") {
        rac::platform::coroutine_create(1u << 20);
        rac::platform::coroutine_start([] { read_nothing(); });
        rac::platform::coroutine_resume();
    } else if (how == "coroutine-throw") {
        rac::platform::coroutine_create(1u << 20);
        rac::platform::coroutine_start([] { throw_it(); });
        rac::platform::coroutine_resume();
    } else if (how == "many") {
        std::vector<std::thread> all;
        std::atomic<bool> go{false};
        for (int i = 0; i < 8; ++i) all.emplace_back([&] {
            while (!go) {}
            read_nothing();
        });
        go = true;
        for (std::thread& t : all) t.join();
    } else if (how == "closing") {
        rac::crash::closing();
        read_nothing();
    } else if (how == "saving") crash_while_saving(fs::path(std::getenv("RAC1_CRASH_DIR")) / "save.bin");
#if !defined(_WIN32)
    else if (how == "lost") lose_the_stack();
    else if (how == "stopped") raise(SIGTERM);
#endif
    else if (how.rfind("run-", 0) == 0) return run_noted(how.substr(4));
    else if (how == "report") {
        const fs::path p = rac::crash::report("VK_ERROR_DEVICE_LOST at vkQueueSubmit");
        std::error_code ec;
        return fs::exists(p, ec) ? 42 : 1;
    }
    return 0;
}

}  // namespace game

// ---- what they left ----

namespace {

int g_failed = 0;
void check(bool ok, const std::string& how, const char* what, const std::string& text = {}) {
    if (ok) return;
    ++g_failed;
    std::printf("FAILED %s: %s\n%s\n", how.c_str(), what, text.c_str());
}

std::string read(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
bool has(const std::string& s, const std::string& what) { return s.find(what) != std::string::npos; }
bool wait_for(const std::function<bool()>& done) {
    for (int i = 0; i < 1000; ++i) {
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return false;
}
std::vector<fs::path> reports(const fs::path& dir) {
    std::vector<fs::path> all;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec))
        if (e.path().extension() == ".txt") all.push_back(e.path());
    return all;
}

struct Crash {
    const char* how;
    const char* function;            // (named in the call stack)
    std::vector<const char*> words;  // (in the report, one of the alternatives of a "a|b")
    int signal;                      // (POSIX: what ends the process)
    bool shown = true;
};

bool any_of(const std::string& text, const std::string& words) {
    for (std::size_t a = 0; a <= words.size();) {
        const std::size_t b = std::min(words.find('|', a), words.size());
        if (has(text, words.substr(a, b - a))) return true;
        a = b + 1;
    }
    return false;
}

int run(const std::string& how) {
    const std::string exe = rac::platform::executable_path().string();
#if defined(_WIN32)
    return std::system(("\"\"" + exe + "\" " + how + " 2> NUL\"").c_str());
#else
    const int r = std::system(("exec '" + exe + "' " + how + " 2> '" + std::string(std::getenv("RAC1_CRASH_DIR")) + "/stderr.log'").c_str());
    return WIFSIGNALED(r) ? 128 + WTERMSIG(r) : WEXITSTATUS(r);
#endif
}

#if defined(_WIN32)
// The first graphics card and its driver's version, both empty when there is none
std::pair<std::string, std::string> first_card() {
    IDXGIFactory1* factory = nullptr;
    IDXGIAdapter1* a = nullptr;
    DXGI_ADAPTER_DESC1 d{};
    LARGE_INTEGER v{};
    std::pair<std::string, std::string> found;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return found;
    if (SUCCEEDED(factory->EnumAdapters1(0, &a))) {
        char name[128] = {}, version[64];
        if (SUCCEEDED(a->GetDesc1(&d)) && SUCCEEDED(a->CheckInterfaceSupport(__uuidof(IDXGIDevice), &v))) {
            WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name, sizeof name - 1, nullptr, nullptr);
            std::snprintf(version, sizeof version, "%u.%u.%u.%u", HIWORD(v.HighPart), LOWORD(v.HighPart), HIWORD(v.LowPart), LOWORD(v.LowPart));
            found = {name, version};
        }
        a->Release();
    }
    factory->Release();
    return found;
}
#endif

int all(const fs::path& scratch) {
    std::error_code ec;
    fs::remove_all(scratch, ec);
    // (a home longer than what the report keeps of a line of the game's: it is taken out before the line is cut)
    const fs::path home = scratch / "home" / "rosalina" / std::string(110, 'h'), bin = scratch / "bin";
    fs::create_directories(home);
    fs::create_directories(bin);
    const auto env = [](const char* n, const std::string& v) { rac::platform::set_environment(n, v); };
    env("RAC1_TEST_HOME", fs::absolute(home).string());
#if defined(_WIN32)
    env("USERPROFILE", fs::absolute(home).string());
    env("USERNAME", "rosalina");
    env("RAC1_CRASH_MESSAGE", "0");  // (a real window, which nobody would close)
    const bool messages = false;
#else
    env("HOME", fs::absolute(home).string());
    env("LC_ALL", "it_IT.UTF-8");
    env("RAC1_TEST_SHOWN", (scratch / "shown.txt").string());
    env("DISPLAY", ":77");  // (none is there: only the stand-ins below run)
    env("XDG_CURRENT_DESKTOP", "KDE");
    env("PATH", fs::absolute(bin).string() + ":" + std::getenv("PATH"));
    for (const char* n : {"kdialog", "osascript"}) {
        std::ofstream(bin / n) << "#!/bin/sh\nfor a in \"$@\"; do echo \"$a\"; done > \"$RAC1_TEST_SHOWN.new\"\nmv \"$RAC1_TEST_SHOWN.new\" \"$RAC1_TEST_SHOWN\"\nexit 1\n";
        fs::permissions(bin / n, fs::perms::owner_all);
    }
    const bool messages = true;
#endif

    const std::vector<Crash> crashes = {
        {"read", "game::read_nothing", {"SIGSEGV|a read of memory", "at address 0x10"}, SIGSEGV},
        {"write", "game::write_nothing", {"SIGSEGV|a write to memory", "at address 0x10"}, SIGSEGV},
        {"call", "game::call_nothing", {"SIGSEGV|no code|a read of memory", "#0 0x0", "game::play"}, SIGSEGV},
        {"overflow", "game::run_out", {"SIGSEGV|SIGBUS|stack overflow"}, SIGSEGV},
#if defined(__x86_64__)
        {"divide", "game::divide", {"SIGFPE|a division by zero"}, SIGFPE},
#endif
        {"throw", "game::throw_it", {"an exception nobody caught", "no such level: ~", "levels"}, SIGABRT},
        {"memory", "game::run_out_of_memory", {"bad_alloc"}, SIGABRT},
        {"abort", "game::give_up", {"What: no function at 0x00123456"}, SIGABRT},
        {"device", "game::lose_the_card", {"What: the graphics driver stopped the graphics card, at vkQueueSubmit"}, SIGABRT},
        {"thread", "game::read_nothing", {"Thread: game|Thread:  ("}, SIGSEGV},
        {"thread-overflow", "game::run_out", {"SIGSEGV|SIGBUS|stack overflow"}, SIGSEGV},
        {"coroutine", "game::read_nothing", {"at address 0x10"}, SIGSEGV},
        {"coroutine-throw", "game::throw_it", {"an exception nobody caught"}, SIGABRT},
        {"many", "game::read_nothing", {"at address 0x10"}, SIGSEGV},
        {"closing", "game::read_nothing", {"a crash while closing"}, SIGSEGV, false},
        {"saving", "game::read_nothing", {"at address 0x10"}, SIGSEGV},
#if !defined(_WIN32) && defined(__x86_64__)
        {"lost", "game::lose_the_stack", {"SIGSEGV", "(the rest could not be read)"}, SIGSEGV},
#endif
    };
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define SANITIZED 1
#endif
#endif
#if defined(SANITIZED)
    std::printf("crash: the crashes skipped, a sanitizer reports them itself\n");
    const bool sanitized = true;
#else
    const bool sanitized = false;
#endif
    for (const Crash& c : crashes) {
        if (sanitized) break;
        const std::string how = c.how;
#if defined(_WIN32)
        // (Wine ends a thread whose stack overflows by itself, no handler asked)
        if (has(how, "overflow") && GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr) {
            std::printf("crash: %s skipped under Wine\n", c.how);
            continue;
        }
#endif
        const fs::path dir = scratch / how;
        fs::create_directories(dir);
        env("RAC1_CRASH_DIR", fs::absolute(dir).string());
        fs::remove(scratch / "shown.txt", ec);
        const int status = run(how);
#if defined(_WIN32)
        check(status == 3, how, "the process ends with 3", std::to_string(status));
#else
        check(status == 128 + c.signal, how, "the process ends with the signal", std::to_string(status));
#endif
        const std::vector<fs::path> files = reports(dir);
        check(files.size() == 1, how, "one report");
        if (files.size() != 1) continue;
        std::string text;
        wait_for([&] { return has(text = read(files[0]), "End of the report.") && (c.function == nullptr || has(text, c.function)); });
        if (c.function != nullptr) check(has(text, c.function), how, "the function is named", text);
        for (const char* w : c.words) check(any_of(text, w), how, w, text);
        for (const char* w : {"[fatal] Crash Test 1.2.3", "Game: crashtest 1.2.3, rac-engine 0.", "Built with: ", "Renderer: Vulkan", "Graphics card: Test GPU", "Driver: not known",
                              "Disc: PAL, from ~", "Level: 7", "System: ", "Switches set: ", "Call stack:", "End of the report."})
            check(has(text, w), how, w, text);
        check(!has(text, "rosalina"), how, "nothing of the user's name", text);
        if (messages && c.shown) {
            std::string shown;
            wait_for([&] { return !(shown = read(scratch / "shown.txt")).empty(); });
            check(has(shown, "Crash Test") && has(shown, "salvataggi") && has(shown, files[0].filename().string()) && has(shown, "https://example.org/issues"), how,
                  "the message", shown);
            check(has(shown, "Il driver") == (how == "device"), how, "the driver's words", shown);
            check(has(read(dir / "stderr.log"), "[fatal] the message: "), how, "a launcher told of the message", read(dir / "stderr.log"));
        } else if (messages) {
            check(!has(read(dir / "stderr.log"), "[fatal] the message: "), how, "a launcher told of no message");
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            check(!fs::exists(scratch / "shown.txt"), how, "no message");
        }
        if (how == "saving") {
            const std::string save = read(dir / "save.bin");
            check(save.size() == 3u << 20 && save.find_first_not_of(save.substr(0, 1)) == std::string::npos, how, "the save is whole");
        }
    }

    // an error the game found itself: the report, and the game goes on
    const fs::path dir = scratch / "report";
    fs::create_directories(dir);
    env("RAC1_CRASH_DIR", fs::absolute(dir).string());
    check(run("report") == 42, "report", "the game goes on");
    const std::vector<fs::path> files = reports(dir);
    check(files.size() == 1, "report", "one report");
    if (!files.empty()) {
        const std::string text = read(files[0]);
        check(has(text, "What: VK_ERROR_DEVICE_LOST at vkQueueSubmit") && has(text, "game::play"), "report", "why and where", text);
    }

    // twenty reports kept, and no file but ours touched
    const fs::path many = scratch / "kept";
    fs::create_directories(many);
    env("RAC1_CRASH_DIR", fs::absolute(many).string());
    char name[64];
    for (int i = 0; i < 25; ++i) {
        std::snprintf(name, sizeof name, "crashtest-crash-20200101-0000%02d.txt", i);
        std::ofstream(many / name) << "old";
    }
    std::ofstream(many / "crashtest-crash-notes-of-mine.txt") << "mine";
    std::ofstream(many / "save.txt") << "mine";
    check(run("report") == 42, "kept", "a report among old ones");
    check(reports(many).size() == 22, "kept", "20 reports and the two other files", std::to_string(reports(many).size()));
    check(fs::exists(many / "save.txt") && fs::exists(many / "crashtest-crash-notes-of-mine.txt"), "kept", "the player's own files");
    check(!fs::exists(many / "crashtest-crash-20200101-000005.txt") && fs::exists(many / "crashtest-crash-20200101-000006.txt"), "kept", "the oldest go");

    // how the run before ended, as the next one finds it (last_run). Each way after a run that ended well
    const fs::path noted = scratch / "noted", config = scratch / "config";
    fs::create_directories(noted);
    fs::create_directories(config);
    env("RAC1_CRASH_DIR", fs::absolute(noted).string());
    env("RAC1_TEST_LAST", fs::absolute(noted / "last").string());
#if defined(_WIN32)
    env("APPDATA", fs::absolute(config).string());
#else
    env("XDG_CONFIG_HOME", fs::absolute(config).string());
#endif
    const auto next = [&](const std::string& how) {
        run("run-" + how);
        return std::atoi(read(noted / "last").c_str()) - 10;  // (what that run found)
    };
    constexpr int kClosed = 0, kCrashed = 1, kStopped = 2;
    next("nothing");
    struct End {
        const char* how;
        int found;
    };
    std::vector<End> ends = {{"nothing", kClosed}, {"exit", kClosed}, {"cut", kStopped}, {"closing-cut", kClosed}, {"asking-cut", kClosed}, {"asked-cut", kStopped}, {"two", kClosed}};
#if !defined(_WIN32)
    for (const End& e : {End{"term", kClosed}, {"int", kClosed}, {"hup", kClosed}, {"killed", kStopped}}) ends.push_back(e);
#endif
    if (!sanitized) for (const End& e : {End{"crash", kCrashed}, {"closing-crash", kClosed}, {"asking-crash", kClosed}}) ends.push_back(e);
    for (const End& e : ends) {
        check(next(e.how) == kClosed, e.how, "nothing left by the run before");
        const int found = next("nothing");
        check(found == e.found, e.how, "how the next run finds it", std::to_string(found));
    }
    next("cut");
    check(next("left") == kStopped && next("nothing") == kStopped && next("nothing") == kClosed, "left", "a question without an answer comes back, once");
    // (Vulkan's old markers say nothing, and go)
    for (const auto& e : fs::directory_iterator(config))
        for (const char* n : {"vk_start_pending", "vk_failed"}) std::ofstream(e.path() / n) << "old";
    check(next("nothing") == kClosed, "old markers", "no crash");
    int left = 0;
    for (const auto& e : fs::recursive_directory_iterator(config)) left += e.is_regular_file();
    check(left == 0, "noted", "nothing stays in the settings folder", std::to_string(left));

    // a run that ends well, or that is asked to end, leaves nothing
    const fs::path none = scratch / "none";
    env("RAC1_CRASH_DIR", fs::absolute(none).string());
#if defined(_WIN32)
    check(run("nothing") == 0, "nothing", "ends well");
#else
    fs::create_directories(none);  // (for stderr.log)
    check(run("nothing") == 0, "nothing", "ends well");
    check(run("stopped") == 128 + SIGTERM, "stopped", "a request to end is no crash");
#endif
    check(reports(none).empty(), "nothing", "no report");
#if defined(_WIN32)
    {  // (a game on Direct3D 12 names its card alone: the driver's version is found after the crash)
        const auto [card, driver] = first_card();
        if (card.empty()) {
            std::printf("crash: no graphics card with a driver version here: the driver's line not checked\n");
        } else {
            const fs::path dir = scratch / "driver";
            fs::create_directories(dir);
            env("RAC1_CRASH_DIR", fs::absolute(dir).string());
            env("RAC1_TEST_GPU", card);
            run("read");
            const std::vector<fs::path> files = reports(dir);
            std::string text;
            if (files.size() == 1) wait_for([&] { return has(text = read(files[0]), "Driver: " + driver); });
            check(has(text, "Driver: " + driver), "driver", card.c_str(), text);
        }
    }
#endif

    std::printf(g_failed == 0 ? "crash: ok\n" : "crash: %d FAILED\n", g_failed);
    return g_failed == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "all") == 0) return all(argc > 2 ? argv[2] : "crash-scratch");
    rac::crash::Options o;
    o.title = "Crash Test";
    o.version = "1.2.3";
    o.report_url = "https://example.org/issues";
    if (rac::crash::start(o)) return 0;
    rac::crash::set(rac::crash::Field::kRenderer, "Vulkan");
    rac::crash::set(rac::crash::Field::kGpu, std::getenv("RAC1_TEST_GPU") != nullptr ? std::getenv("RAC1_TEST_GPU") : "Test GPU");
    const char* home = std::getenv("RAC1_TEST_HOME");
    rac::crash::set(rac::crash::Field::kDisc, ("PAL, from " + std::string(home != nullptr ? home : "") + "/disc.iso").c_str());
    rac::crash::set_level(7);
    return argc > 1 ? game::play(argv[1]) : 0;
}
