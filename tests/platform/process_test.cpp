// tests/platform: the player's folders, the environment, the programs the game starts, its threads (rac/platform/platform.h):
//   process_test <scratch dir>     it starts itself with --args, --exit and --relaunch
#include "check.h"

#include <rac/platform/platform.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
namespace platform = rac::platform;

namespace {

std::string text(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
std::string utf8(const fs::path& p) {
    const std::u8string s = p.u8string();
    return {s.begin(), s.end()};
}

// the arguments a program was given, one after another with a line's end each, into the file that is the first of them
int say_args(int argc, char** argv) {
    std::string all;
    for (int i = 3; i < argc; ++i) all += std::string(argv[i]) + "\n";
    std::ofstream(argv[2], std::ios::binary) << all;
    std::printf("this is not to be seen\n");
    return 0;
}

void programs(const fs::path& dir) {
    const std::string self = utf8(platform::executable_path());
    CHECK(!self.empty() && fs::exists(platform::executable_path()));
    CHECK(platform::run_quiet({self, "--exit", "0"}) == 0 && platform::run_quiet({self, "--exit", "7"}) == 7);
    CHECK(platform::run_quiet({"a-program-nobody-has"}) == -1);
    // each argument reaches the program as it was: a mod's folder may be called anything
    const std::vector<std::string> args = {"plain", "", "two words", "C:\\folder\\", "C:\\two words\\", "a\"quote", "\\\"both\\\\\"", "tab\there", "100%", "a&b|c>d", "$HOME `x` 'y'",
                                           "*", "Perch\xc3\xa9", "\xe3\x83\xa9"};
    std::vector<std::string> cmd = {self, "--args", utf8(dir / "args.txt")};
    cmd.insert(cmd.end(), args.begin(), args.end());
    CHECK(platform::run_quiet(cmd) == 0);
    std::string want;
    for (const std::string& a : args) want += a + "\n";
    CHECK(text(dir / "args.txt") == want);
}

void environment() {
    platform::set_environment("RAC9_TEST_A", "one");
    platform::set_environment("RAC9_TEST_B", std::string("t\xc3\xa8 = two"));
    const char* b = std::getenv("RAC9_TEST_B");
    CHECK(std::strcmp(std::getenv("RAC9_TEST_A"), "one") == 0 && b != nullptr && std::string(b) == "t\xc3\xa8 = two");
    std::vector<std::string> names = platform::environment_names("RAC9_TEST_");
    std::sort(names.begin(), names.end());
    CHECK((names == std::vector<std::string>{"RAC9_TEST_A", "RAC9_TEST_B"}));
    // (a program started after sees them, and not the one taken away)
    platform::unset_environment("RAC9_TEST_A");
    CHECK(std::getenv("RAC9_TEST_A") == nullptr && platform::environment_names("RAC9_TEST_").size() == 1);
    const std::string self = utf8(platform::executable_path());
    CHECK(platform::run_quiet({self, "--has", "RAC9_TEST_A"}) == 1 && platform::run_quiet({self, "--has", "RAC9_TEST_B"}) == 0);
    platform::unset_environment("RAC9_TEST_B");
}

void folders(const fs::path& dir) {
    const fs::path base = fs::absolute(dir);
#if defined(_WIN32)
    platform::set_environment("APPDATA", utf8(base / "roaming"));
    CHECK(platform::config_dir() == base / "roaming" / "platformtest" && platform::data_dir() == platform::config_dir());
    platform::unset_environment("APPDATA");
    platform::set_environment("USERPROFILE", utf8(base));
    CHECK(platform::config_dir() == base / "AppData" / "Roaming" / "platformtest");
    platform::unset_environment("USERPROFILE");
    CHECK(platform::config_dir().empty() && platform::data_dir().empty());
    const std::string l = platform::system_language();
    CHECK(l.empty() || l.size() == 2);
#else
    platform::set_environment("HOME", utf8(base));
#if !defined(__APPLE__)
    platform::set_environment("XDG_CONFIG_HOME", utf8(base / "c"));
    platform::set_environment("XDG_DATA_HOME", utf8(base / "d"));
    CHECK(platform::config_dir() == base / "c" / "platformtest" && platform::data_dir() == base / "d" / "platformtest");
    platform::set_environment("XDG_CONFIG_HOME", "");
    platform::unset_environment("XDG_DATA_HOME");
    CHECK(platform::config_dir() == base / ".config" / "platformtest" && platform::data_dir() == base / ".local" / "share" / "platformtest");
#endif
    platform::unset_environment("HOME");
    CHECK(platform::config_dir().empty() && platform::data_dir().empty());
    for (const char* v : {"LC_ALL", "LC_MESSAGES", "LANG"}) platform::unset_environment(v);
    CHECK(platform::system_language().empty());
    platform::set_environment("LANG", "it_IT.UTF-8");
    CHECK(platform::system_language() == "it");
    platform::set_environment("LC_ALL", "fr");
    CHECK(platform::system_language() == "fr");
    platform::set_environment("LC_ALL", "C.UTF-8");
    CHECK(platform::system_language().empty());
#endif
}

void threads_and_time() {
    std::atomic<bool> stop{false};
    std::atomic<std::uint64_t> id{0};
    std::thread other([&] {
        platform::set_thread_name("a thread with a long name");
        id = platform::thread_id();
        const double from = platform::thread_cpu_ms();
        while (platform::thread_cpu_ms() - from < 30.0) {}  // (its own time goes on while it works)
        while (!stop) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    });
    while (id == 0) std::this_thread::yield();
    CHECK(id != platform::thread_id() && platform::thread_id() != 0);
    std::vector<platform::ThreadTime> all;
    bool found = false;
    for (int i = 0; i < 200 && !found; ++i) {  // (Windows' list is made beside, ready a little later)
        if (platform::process_threads(&all)) found = std::any_of(all.begin(), all.end(), [&](const platform::ThreadTime& t) { return t.tid == id; });
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(found);
    stop = true;
    other.join();
    platform::ProcessMemory mem;
    CHECK(platform::process_memory(&mem) && mem.resident > 0 && mem.resident_peak >= mem.resident / 2);
    CHECK(platform::cpu_count() >= 1 && platform::process_cpu_ms() >= 0.0);
    std::tm utc{}, local{};
    CHECK(platform::utc_time(86400, &utc) && utc.tm_year == 70 && utc.tm_mon == 0 && utc.tm_mday == 2 && utc.tm_hour == 0);
    CHECK(platform::local_time(1700000000, &local) && local.tm_year == 123 && local.tm_mon == 10);
    void* frames[16];
    platform::print_backtrace_frames(frames, platform::capture_backtrace(frames, 16));
    platform::process_begin(), platform::process_end();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 3 && std::strcmp(argv[1], "--args") == 0) return say_args(argc, argv);
    if (argc == 3 && std::strcmp(argv[1], "--exit") == 0) return std::atoi(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "--has") == 0) return std::getenv(argv[2]) != nullptr ? 0 : 1;
    if (argc == 3 && std::strcmp(argv[1], "--relaunch") == 0) {  // (as after "Restart now": the same arguments, and the mark that it is the second time)
        if (std::getenv("RAC9_RELAUNCHED") != nullptr) {
            std::ofstream(fs::path(argv[2]) / "again.tmp") << "again";
            fs::rename(fs::path(argv[2]) / "again.tmp", fs::path(argv[2]) / "again");
            return 0;
        }
        platform::set_environment("RAC9_RELAUNCHED", "1");
        return platform::can_relaunch_self(argc, argv) && platform::relaunch_self(argc, argv) ? 0 : 3;
    }
    if (argc != 2) return std::printf("process_test <scratch dir>\n"), 2;
    const fs::path dir = fs::path(argv[1]) / fs::path(u8"a folder \u00e8");
    fs::remove_all(argv[1]);
    fs::create_directories(dir);
    programs(dir);
    environment();
    CHECK(platform::run_quiet({utf8(platform::executable_path()), "--relaunch", utf8(dir)}) == 0);
    for (int i = 0; i < 1000 && !fs::exists(dir / "again"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(text(dir / "again") == "again");
    threads_and_time();
    folders(dir);
    std::error_code ec;
    fs::remove_all(argv[1], ec);
    return finished("process");
}
