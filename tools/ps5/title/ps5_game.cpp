// tools/ps5/title/ps5_game.cpp: a game that uses GLFW as a program of the launcher's PS5 app (rac-native-launcher's ps5/README.md):
// the game's own main, renamed (RacPs5.cmake), with what the other systems' folders and environment give it. The program is
// /app0/games/<id>/<id>.bin, the game's folder the one its relative paths start at (its assets/ there: ps5_paths.c); the settings, the saves, the log (game.txt) and
// the shaders' cache are in /app0/data/<id>. launch.txt there is the launcher's (the disc image), env.txt the player's own:
// NAME=value a line. At the game's end the app becomes the launcher again. RAC_PS5_GAME: the id; RAC_PS5_ENV: the variables' prefix.
#include <fcntl.h>
#include <ps5platform/context.h>
#include <pthread.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

#include "ps5_sce.h"

int rac_game_main(int argc, char** argv);
extern "C" {
extern const char rac_ps5_dir[];  // (ps5_paths.c)
const char rac_ps5_dir[] = "/app0/games/" RAC_PS5_GAME;
void rac_ps5_log_start(int fd);  // (ps5_log.c)
void rac_ps5_log_flush(void);
void rac_ps5_log_crash(void);
void rac_ps5_triggers(const uint8_t l2[4], const uint8_t r2[4]);  // (ps5_triggers.c)
void rac_ps5_light(int on, int red, int green, int blue);
}

namespace {
int g_log = STDERR_FILENO, g_status = 1;

void put(const char* s) { (void)!write(g_log, s, std::strlen(s)); }  // (signal-safe)
const char* const g_back_after_stop[] = {"--from=" RAC_PS5_GAME, "--status=139", nullptr};
void put_hex(const char* what, std::uintptr_t a) {
    char s[17] = {};
    for (int i = 15; i >= 0; --i, a >>= 4) s[i] = "0123456789abcdef"[a & 15];
    put(what), put(s);
}
// The log's last lines: the signal, the address, where the program was (the instruction, against rac_game_main's own address), the
// return addresses the frame pointers give; then the launcher instead of the console's error page
void on_signal(int sig, siginfo_t* info, void* context) {
    static volatile sig_atomic_t dying = 0;
    if (dying++ == 0) {
        rac_ps5_log_crash();
        char s[64] = "\nSTOPPED in the game by signal 00 at 0x0000000000000000\n";
        char* const n = std::strstr(s, "00 at");
        n[0] = static_cast<char>('0' + sig / 10 % 10), n[1] = static_cast<char>('0' + sig % 10);
        std::uintptr_t a = info != nullptr ? reinterpret_cast<std::uintptr_t>(info->si_addr) : 0;
        for (char* p = n + 8 + 15; p >= n + 8; --p, a >>= 4) *p = "0123456789abcdef"[a & 15];
        put(s);
        const auto& m = static_cast<const ucontext_t*>(context)->uc_mcontext;
        put_hex("the instruction ", static_cast<std::uintptr_t>(m.mc_rip));
        put_hex("; rac_game_main ", reinterpret_cast<std::uintptr_t>(&rac_game_main));
        put_hex("; the stack's top ", static_cast<std::uintptr_t>(m.mc_rsp)), put("\n");
        fsync(g_log);
        const auto* bp = reinterpret_cast<const std::uintptr_t*>(m.mc_rbp);
        const std::uintptr_t from = static_cast<std::uintptr_t>(m.mc_rsp);
        for (int i = 0; i < 24; ++i) {  // (only up the same stack)
            const auto at = reinterpret_cast<std::uintptr_t>(bp);
            if (at < from || at > from + (16u << 20) || (at & 7) != 0) break;
            put_hex(i == 0 ? "called from " : " ", bp[1]);
            const auto* up = reinterpret_cast<const std::uintptr_t*>(bp[0]);
            if (up <= bp) break;
            bp = up;
        }
        put("\n");
        fsync(g_log);
        if (sceSystemServiceLoadExec("/app0/eboot.bin", g_back_after_stop) >= 0) sleep(10);  // (accepted: replaced a moment later)
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

}  // namespace

// The program's end: the app becomes the launcher again. The games' own _Exit calls come here too (RacPs5.cmake)
extern "C" [[noreturn]] void rac_ps5_leave(int status_code) {
    constexpr uint8_t none[4] = {};
    rac_ps5_triggers(none, none);
    rac_ps5_light(0, 0, 0, 0);
    std::fprintf(stderr, RAC_PS5_GAME "-native: ended with %d\n", status_code);
    std::fflush(nullptr);
    rac_ps5_log_flush();
    fsync(g_log);
    const std::string status = "--status=" + std::to_string(status_code);
    const char* const back[] = {"--from=" RAC_PS5_GAME, status.c_str(), nullptr};
    if (const int r = sceSystemServiceLoadExec("/app0/eboot.bin", back); r < 0) std::fprintf(stderr, "LoadExec: 0x%08x\n", static_cast<unsigned>(r));
    rac_ps5_log_flush();
    for (;;) sleep(1);  // (accepted, the process is replaced a moment later)
}

namespace {
void read_env(const std::string& file) {
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        const std::size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos || eq == 0) continue;
        setenv(line.substr(0, eq).c_str(), line.c_str() + eq + 1, 1);
        std::fprintf(stderr, "%s: %s\n", file.c_str(), line.c_str());
    }
}

void* run(void*) {
    std::string name = "/app0/games/" RAC_PS5_GAME "/" RAC_PS5_GAME ".bin";
    char* argv[] = {name.data(), nullptr};
    g_status = rac_game_main(1, argv);
    return nullptr;
}
}  // namespace

// The game's own handlers are not installed (their report walks the stack with what an app has not): these stay. RacPs5.cmake
void rac_ps5_signals() {
    static char stack[64 * 1024];
    stack_t ss{};
    ss.ss_sp = stack;
    ss.ss_size = sizeof stack;
    sigaltstack(&ss, nullptr);
    struct sigaction sa {};
    sa.sa_sigaction = on_signal;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (const int s : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGSYS}) sigaction(s, &sa, nullptr);
}

int main() {
    const std::string dir = "/app0/data/" RAC_PS5_GAME, log = dir + "/game.txt";
    mkdir("/app0/data", 0777);
    mkdir(dir.c_str(), 0777);
    std::rename(log.c_str(), (dir + "/game.prev.txt").c_str());
    if (const int fd = open(log.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0666); fd >= 0) {
        g_log = fd;
        // (by freopen: the console's C library does not have to write through the descriptors 1 and 2)
        if (std::freopen(log.c_str(), "a", stdout) == nullptr || std::freopen(log.c_str(), "a", stderr) == nullptr) put("no output of the game\n");
        rac_ps5_log_start(fd);
    }
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    rac_ps5_signals();
    std::fprintf(stderr, RAC_PS5_GAME "-native on the PS5\n");
    setenv(RAC_PS5_ENV "HOME", dir.c_str(), 1);  // (rac::platform's config_dir and data_dir)
    setenv("HOME", dir.c_str(), 1);
    setenv("XDG_CONFIG_HOME", dir.c_str(), 1);
    setenv("XDG_DATA_HOME", dir.c_str(), 1);
    const std::string cache = dir + "/shaders";
    mkdir(cache.c_str(), 0777);
    setenv("MESA_SHADER_CACHE_DIR", cache.c_str(), 1);
    if (getegid() != getgid()) (void)!setegid(getgid());  // (Mesa keeps no cache for a program whose two groups differ)
    setenv(RAC_PS5_ENV "SESSION_RAM_MB", "64", 0);
    setenv(RAC_PS5_ENV "RENDERER", "vulkan", 0);
    setenv(RAC_PS5_ENV "FULLSCREEN", "1", 0);
    setenv(RAC_PS5_ENV "RT", "0", 0);                  // (ray queries and the present's feedback: not tried on the console yet)
    setenv(RAC_PS5_ENV "VK_NO_PRESENT_WAIT", "1", 0);
    setenv(RAC_PS5_ENV "READ_ISO", "1", 0);  // (rac1: the disc read from its image, not from the files the setup extracts)
    setenv(RAC_PS5_ENV "RC1_SAVES", "/app0/data/rac1", 0);  // (rac3: what the player has from the games before)
    setenv(RAC_PS5_ENV "RC2_SAVES", "/app0/data/rac2", 0);
    read_env(dir + "/launch.txt");
    read_env(dir + "/env.txt");
    // (on a stack larger than an app's first thread has, 2 MB)
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 64u << 20);
    pthread_t t{};
    if (pthread_create(&t, &attr, run, nullptr) == 0) pthread_join(t, nullptr);
    else run(nullptr);
    rac_ps5_leave(g_status);
}
