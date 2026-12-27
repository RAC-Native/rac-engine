// Linux and macOS: the signals. See crash.h. on_signal runs in a process that may be broken anywhere: system calls and static
// storage; the one exception is backtrace(3), whose library is loaded beforehand and which comes last. If it faults or never
// returns, what is written stays and the message is still shown.
#include "internal.h"

#include <rac/core/env.h>
#include <rac/platform/platform.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>

#include <fcntl.h>
#include <pthread.h>
#include <pwd.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__GLIBC__) || defined(__APPLE__)
#include <execinfo.h>
#define RAC_CRASH_BACKTRACE 1
#endif
#if defined(__APPLE__)
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach/mach.h>
#include <sys/sysctl.h>
#include <sys/ucontext.h>
extern char** environ;  // (declared by no header there)
#else
#include <link.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <ucontext.h>
#endif

extern char** environ;

namespace rac::crash {

namespace detail {
void install_terminate();

namespace {

int g_fd = -1;
char g_system[192];
char g_cpu[128];
char g_exe[2048];
// (the message process's environment, made at the start: this one's, the report's path and whether to show it)
char** g_env = nullptr;
char g_env_file[2200];
char g_env_shown[64];

std::atomic<std::uint64_t> g_owner{0};  // (the thread whose crash is reported, 0: none)
std::atomic<int> g_signal{0};
ucontext_t* g_context = nullptr;
#if !defined(__APPLE__)
std::uint64_t g_exe_bias = 0, g_exe_lo = 0, g_exe_hi = 0;  // (the program's place in memory)
#endif

constexpr std::size_t kAltStack = 256 * 1024;
[[maybe_unused]] char g_alt_stack[kAltStack];

struct Registers {
    std::uint64_t pc = 0, sp = 0, link = 0;  // (link: ARM's return address, where a call through a null pointer came from)
};
Registers registers(const ucontext_t* c) {
    Registers r;
    if (c == nullptr) return r;
#if defined(__APPLE__) && defined(__aarch64__)
    r.pc = __darwin_arm_thread_state64_get_pc(c->uc_mcontext->__ss);
    r.sp = __darwin_arm_thread_state64_get_sp(c->uc_mcontext->__ss);
    r.link = __darwin_arm_thread_state64_get_lr(c->uc_mcontext->__ss);
#elif defined(__APPLE__) && defined(__x86_64__)
    r.pc = c->uc_mcontext->__ss.__rip;
    r.sp = c->uc_mcontext->__ss.__rsp;
#elif defined(__linux__) && defined(__x86_64__)
    r.pc = static_cast<std::uint64_t>(c->uc_mcontext.gregs[REG_RIP]);
    r.sp = static_cast<std::uint64_t>(c->uc_mcontext.gregs[REG_RSP]);
#elif defined(__linux__) && defined(__aarch64__)
    r.pc = c->uc_mcontext.pc;
    r.sp = c->uc_mcontext.sp;
    r.link = c->uc_mcontext.regs[30];
#endif
    return r;
}

void registers_write(const ucontext_t* c) {
    if (c == nullptr) return;
#if defined(__linux__) && defined(__x86_64__)
    static const struct {
        const char* name;
        int at;
    } kRegs[] = {{"rip ", REG_RIP}, {"rsp ", REG_RSP}, {"rbp ", REG_RBP}, {"rax ", REG_RAX}, {"rbx ", REG_RBX}, {"rcx ", REG_RCX},
                 {"rdx ", REG_RDX}, {"rsi ", REG_RSI}, {"rdi ", REG_RDI}, {"r8 ", REG_R8},   {"r9 ", REG_R9},   {"r10 ", REG_R10},
                 {"r11 ", REG_R11}, {"r12 ", REG_R12}, {"r13 ", REG_R13}, {"r14 ", REG_R14}, {"r15 ", REG_R15}, {"flags ", REG_EFL}};
    Line l;
    int n = 0;
    for (const auto& r : kRegs) {
        l.text(n % 6 == 0 ? "Registers: " : ", ").text(r.name).hex(static_cast<std::uint64_t>(c->uc_mcontext.gregs[r.at]));
        if (++n % 6 == 0) l.end();
    }
#else
    const Registers r = registers(c);
    Line().text("Registers: pc ").hex(r.pc).text(", sp ").hex(r.sp).text(", link ").hex(r.link).end();
#endif
}

#if defined(__linux__)
// The file mapped at `address` and its first mapping (/proc/self/maps, read with system calls)
struct Mapped {
    char name[256];
    std::uint64_t base;
};
bool mapped(std::uint64_t address, Mapped& out) {
    const int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    static char buf[4096], line[1024], file[1024];
    std::size_t len = 0;
    std::uint64_t base = 0;
    file[0] = 0;
    bool found = false;
    for (ssize_t r; !found && (r = read(fd, buf, sizeof buf)) > 0;)
        for (ssize_t i = 0; i < r && !found; ++i) {
            if (buf[i] != '\n') {
                if (len + 1 < sizeof line) line[len++] = buf[i];
                continue;
            }
            line[len] = 0;
            len = 0;
            const char* p = line;
            const auto number = [&p] {
                std::uint64_t v = 0;
                for (;; ++p) {
                    if (*p >= '0' && *p <= '9') v = v * 16 + static_cast<std::uint64_t>(*p - '0');
                    else if (*p >= 'a' && *p <= 'f') v = v * 16 + static_cast<std::uint64_t>(*p - 'a' + 10);
                    else return v;
                }
            };
            const std::uint64_t lo = number();
            if (*p == '-') ++p;
            const std::uint64_t hi = number();
            const char* name = line;  // (the 6th column: a path may hold spaces)
            for (int column = 0; column < 5 && *name != 0; ++column) {
                while (*name != 0 && *name != ' ') ++name;
                while (*name == ' ') ++name;
            }
            if (std::strcmp(name, file) != 0) std::strcpy(file, name), base = lo;
            if (address < lo || address >= hi) continue;
            found = true;
            std::size_t n = std::strlen(name);
            if (n >= sizeof out.name) name += n - sizeof out.name + 1;  // (its end: the last part is the one written)
            std::strcpy(out.name, name);
            out.base = base;
        }
    close(fd);
    return found && out.name[0] != 0;
}
#endif

void frame(int index, std::uint64_t a) {
#if defined(__APPLE__)
    Dl_info d{};
    if (a != 0 && dladdr(reinterpret_cast<void*>(a), &d) != 0 && d.dli_fname != nullptr)
        return frame_line(index, a, d.dli_fname, a - reinterpret_cast<std::uint64_t>(d.dli_fbase), d.dli_sname);
#else
    if (a >= g_exe_lo && a < g_exe_hi) return frame_line(index, a, g_program, a - g_exe_bias);
    static Mapped m;
    if (a != 0 && mapped(a, m)) return frame_line(index, a, m.name, a - m.base);
#endif
    frame_line(index, a, nullptr, 0);
}

// Whether a program or a library is at `a` (a crash can be a call to an address that is no code)
bool code_at(std::uint64_t a) {
#if defined(__APPLE__)
    Dl_info d{};
    return a != 0 && dladdr(reinterpret_cast<void*>(a), &d) != 0;
#else
    static Mapped m;
    return (a >= g_exe_lo && a < g_exe_hi) || (a != 0 && mapped(a, m) && m.name[0] == '/');
#endif
}

// The calling thread's frames; from `pc` on when it is among them (a crash's: not the handler's own)
void frames(int index, std::uint64_t pc) {
#if RAC_CRASH_BACKTRACE
    static void* f[96];
    const int n = backtrace(f, static_cast<int>(sizeof f / sizeof f[0]));
    int from = 0;
    for (int i = 0; i < n && from == 0 && pc != 0; ++i)
        if (reinterpret_cast<std::uint64_t>(f[i]) == pc) from = i + 1;  // (written already)
    for (int i = from; i < n; ++i) frame(index++, reinterpret_cast<std::uint64_t>(f[i]));
#else
    (void)index, (void)pc;
#endif
}

void crash_stack() {
    registers_write(g_context);
    Line().text("Call stack:").end();
    Registers r = registers(g_context);
    int index = 0;
    frame(index++, r.pc);  // (first: the rest may not be readable)
    if (!code_at(r.pc)) {  // (who called it: the walk goes on from there, as if the call had returned)
#if defined(__linux__) && defined(__x86_64__)
        std::memcpy(&r.pc, reinterpret_cast<const void*>(r.sp), sizeof r.pc);
        g_context->uc_mcontext.gregs[REG_RIP] = static_cast<greg_t>(r.pc);
        g_context->uc_mcontext.gregs[REG_RSP] = static_cast<greg_t>(r.sp + 8);
#elif defined(__linux__) && defined(__aarch64__)
        g_context->uc_mcontext.pc = r.pc = r.link;
#elif defined(__APPLE__) && defined(__x86_64__)
        std::memcpy(&r.pc, reinterpret_cast<const void*>(r.sp), sizeof r.pc);
#else
        r.pc = r.link;
#endif
        frame(index++, r.pc);
    }
    frames(index, r.pc);
}

// The end of a crashed process: the message's process started, then the signal's own action (a core file where the system keeps them)
void finish(int sig) {
    hand_over();
    std::signal(sig, SIG_DFL);
    raise(sig);
}

void on_signal(int sig, siginfo_t* si, void* context) {
    const int saved = errno;
    std::uint64_t none = 0;
    const std::uint64_t me = os_thread_id();
    if (!g_owner.compare_exchange_strong(none, me)) {
        if (none != me && sig != SIGALRM)
            for (;;) pause();  // (another thread's crash is being reported: its end is this one's too)
        // (the report itself crashed, or took too long: what is written is kept)
        Line().text(sig == SIGALRM ? "(the rest could not be read in time)" : "(the rest could not be read)").end();
        finish(g_signal.load());
        return;
    }
    g_signal.store(sig);
    g_context = static_cast<ucontext_t*>(context);
    struct sigaction sa {};
    sa.sa_sigaction = on_signal;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGALRM, &sa, nullptr);
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGALRM);
    pthread_sigmask(SIG_UNBLOCK, &set, nullptr);

    Cause c;
    c.what = sig == SIGSEGV   ? "SIGSEGV, memory that is not there"
             : sig == SIGBUS  ? "SIGBUS, memory that cannot be read"
             : sig == SIGFPE  ? "SIGFPE, a division that has no result"
             : sig == SIGILL  ? "SIGILL, an instruction that does not exist"
             : sig == SIGTRAP ? "SIGTRAP"
                              : "SIGABRT";
    c.has_address = si != nullptr && sig != SIGABRT && si->si_code > 0;  // (0 and below: sent by a process)
    if (c.has_address) c.address = reinterpret_cast<std::uint64_t>(si->si_addr);
    alarm(200);  // (Options::on_crash may be a debugger's work: crash_stack's own limit is below)
    write_report(c, [] {
        alarm(10);
        crash_stack();
        alarm(0);
    });
    finish(sig);
    errno = saved;
}

}  // namespace

std::int64_t os_now() {
    timespec t{};
    clock_gettime(CLOCK_REALTIME, &t);
    return static_cast<std::int64_t>(t.tv_sec);
}

bool os_open_report(const char* path) {
    static char dir[2048];
    std::strncpy(dir, path, sizeof dir - 1);
    for (char* p = dir + 1; *p != 0; ++p)
        if (*p == '/') {
            *p = 0;
            mkdir(dir, 0700);  // (there already: an error that says nothing)
            *p = '/';
        }
    g_fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    return g_fd >= 0;
}
void os_close_report() {
    if (g_fd >= 0) close(g_fd);
    g_fd = -1;
}
void os_write(const char* s, std::size_t n) {
    for (const int fd : {g_fd, 2}) {
        if (fd < 0) continue;
        for (std::size_t at = 0; at < n;) {
            const ssize_t w = write(fd, s + at, n - at);
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) break;
            at += static_cast<std::size_t>(w);
        }
    }
}

std::uint64_t os_thread_id() {
#if defined(__APPLE__)
    std::uint64_t id = 0;
    pthread_threadid_np(nullptr, &id);
    return id;
#else
    return static_cast<std::uint64_t>(syscall(SYS_gettid));
#endif
}
void os_thread_name(char* out, std::size_t cap) {
#if defined(__APPLE__)
    pthread_getname_np(pthread_self(), out, cap);
#else
    if (cap >= 16) prctl(PR_GET_NAME, reinterpret_cast<unsigned long>(out), 0, 0, 0);
#endif
}

std::uint64_t os_memory() {
#if defined(__APPLE__)
    mach_task_basic_info i{};
    mach_msg_type_number_t n = MACH_TASK_BASIC_INFO_COUNT;
    return task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&i), &n) == KERN_SUCCESS ? i.resident_size : 0;
#else
    char b[128] = {};
    const int fd = open("/proc/self/statm", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    const ssize_t n = read(fd, b, sizeof b - 1);
    close(fd);
    std::uint64_t v[2] = {};
    int k = 0;
    for (ssize_t i = 0; i < n && k < 2; ++i) {
        if (b[i] >= '0' && b[i] <= '9') v[k] = v[k] * 10 + static_cast<std::uint64_t>(b[i] - '0');
        else ++k;
    }
    return v[1] * static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE));
#endif
}

void os_facts() {
    utsname u{};
    uname(&u);  // (not its nodename: the computer's own name)
#if defined(__APPLE__)
    char version[32] = {}, cpu[96] = {};
    std::size_t n = sizeof version;
    sysctlbyname("kern.osproductversion", version, &n, nullptr, 0);
    n = sizeof cpu;
    sysctlbyname("machdep.cpu.brand_string", cpu, &n, nullptr, 0);
    std::snprintf(g_system, sizeof g_system, "macOS %s (%s)", version, u.machine);
    std::snprintf(g_cpu, sizeof g_cpu, "%s", cpu);
#else
    std::string name = u.sysname, l;
    for (std::ifstream f("/etc/os-release"); std::getline(f, l);)
        if (l.rfind("PRETTY_NAME=", 0) == 0) name = l.substr(12);
    if (name.size() > 2 && name.front() == '"') name = name.substr(1, name.size() - 2);
    const char* session = std::getenv("XDG_SESSION_TYPE");
    std::snprintf(g_system, sizeof g_system, "%.80s, Linux %.60s (%.12s), %.16s", name.c_str(), u.release, u.machine, session != nullptr ? session : "no session");
    for (std::ifstream f("/proc/cpuinfo"); std::getline(f, l);)
        if (l.rfind("model name", 0) == 0) {
            std::snprintf(g_cpu, sizeof g_cpu, "%s", l.substr(std::min(l.size(), l.find(':') + 2)).c_str());
            break;
        }
#endif
}
void os_facts_write() {
    Line().text("System: ").text(g_system).end();
    if (g_cpu[0] != 0) Line().text("Processor: ").text(g_cpu).end();
}

std::string os_driver(const std::string&) { return {}; }  // (Vulkan and OpenGL say it themselves)

void os_stack_here() {
    Line().text("Call stack:").end();
    frames(0, 0);
}

// ---- this run's file (last_run.cpp) ----

namespace {
int g_run = -1;
char g_run_path[2048];

void on_end(int sig) {
    const int saved = errno;
    run_closed();
    std::signal(sig, SIG_DFL);
    raise(sig);  // (held back while this handler runs: it ends the process when it returns)
    errno = saved;
}
}  // namespace

bool os_run_open(const std::filesystem::path& path) {
    if (path.native().size() >= sizeof g_run_path) return false;
    std::snprintf(g_run_path, sizeof g_run_path, "%s", path.c_str());
    g_run = open(g_run_path, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (g_run < 0) return false;
    flock(g_run, LOCK_EX | LOCK_NB);
    return true;
}
void os_run_write(const char* word, std::size_t n) {
    if (g_run >= 0 && pwrite(g_run, word, n, 0) < 0) return;  // (a full disk: the run is not noted)
}
void os_run_remove() { unlink(g_run_path); }
bool os_run_take(const std::filesystem::path& path, std::string* word) {
    const int fd = open(path.c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0) return false;
    const bool runs = flock(fd, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK;
    char b[32];
    const ssize_t n = runs ? 0 : pread(fd, b, sizeof b, 0);
    if (n > 0) word->assign(b, static_cast<std::size_t>(n));
    close(fd);
    return !runs;
}
void os_run_end_hooks() {
    for (const int sig : {SIGTERM, SIGINT, SIGHUP}) {
        struct sigaction was {};
        if (sigaction(sig, nullptr, &was) != 0 || (was.sa_flags & SA_SIGINFO) != 0 || was.sa_handler != SIG_DFL) continue;  // (ignored, as under nohup, or the game's)
        struct sigaction sa {};
        sa.sa_handler = on_end;
        sigemptyset(&sa.sa_mask);
        sigaction(sig, &sa, nullptr);
    }
}
std::uint64_t os_process_id() { return static_cast<std::uint64_t>(getpid()); }

void os_install() {
    const passwd* pw = getpwuid(getuid());
    const char* user = pw != nullptr ? pw->pw_name : std::getenv("USER");
    std::string real;  // (a home that is a link: some paths have its target)
    if (const char* h = std::getenv("HOME"); h != nullptr) {
        std::error_code ec;
        real = std::filesystem::canonical(h, ec).string();
    }
    const char* const homes[] = {std::getenv("HOME"), pw != nullptr ? pw->pw_dir : nullptr, real.empty() ? nullptr : real.c_str()};
    scrub_setup(homes, 3, user);

    std::snprintf(g_exe, sizeof g_exe, "%s", platform::executable_path().c_str());
    int n = 0;
    while (environ != nullptr && environ[n] != nullptr) ++n;
    g_env = static_cast<char**>(std::calloc(static_cast<std::size_t>(n) + 3, sizeof(char*)));  // (kept to the end)
    if (g_env != nullptr) {
        g_env[0] = g_env_file;
        g_env[1] = g_env_shown;
        for (int i = 0; i < n; ++i) g_env[i + 2] = strdup(environ[i]);
    }

#if defined(__linux__)
    dl_iterate_phdr([](dl_phdr_info* i, std::size_t, void*) {  // (the first is the program)
        g_exe_bias = i->dlpi_addr;
        g_exe_lo = ~0ull;
        for (int k = 0; k < i->dlpi_phnum; ++k) {
            const auto& h = i->dlpi_phdr[k];
            if (h.p_type != PT_LOAD) continue;
            g_exe_lo = std::min<std::uint64_t>(g_exe_lo, i->dlpi_addr + h.p_vaddr);
            g_exe_hi = std::max<std::uint64_t>(g_exe_hi, i->dlpi_addr + h.p_vaddr + h.p_memsz);
        }
        return 1;
    }, nullptr);
#endif
    install_terminate();
#if !defined(RAC_CRASH_SANITIZED)
#if RAC_CRASH_BACKTRACE
    void* warm[4];
    backtrace(warm, 4);  // (the unwinder's library loaded now, not in the handler)
#endif
    stack_t ss{};
    ss.ss_sp = g_alt_stack;
    ss.ss_size = sizeof g_alt_stack;
    sigaltstack(&ss, nullptr);
    struct sigaction sa {};
    sa.sa_sigaction = on_signal;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER;  // (NODEFER: the report's own crash comes back here, not to the kernel's end)
    sigemptyset(&sa.sa_mask);
    for (const int sig : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGTRAP, SIGABRT}) sigaction(sig, &sa, nullptr);
#endif
}

bool os_spawn(const char* report) {
    if (g_env == nullptr || g_exe[0] == 0) return false;
    const auto put = [](char* to, std::size_t cap, const char* a, const char* b) {
        std::size_t n = 0;
        for (const char* s : {a, b})
            for (; *s != 0 && n + 1 < cap; ++s) to[n++] = *s;
        to[n] = 0;
    };
    put(g_env_file, sizeof g_env_file, RAC_ENV("CRASH_FILE") "=", report);
    put(g_env_shown, sizeof g_env_shown, RAC_ENV("CRASH_SHOWN") "=", g_shown);
    // (fork's C library part takes locks the crash may hold: the system call alone where there is one)
#if defined(__linux__) && defined(SYS_fork)
    const long pid = syscall(SYS_fork);
#elif defined(__linux__)
    const long pid = syscall(SYS_clone, SIGCHLD, 0, 0, 0, 0);
#else
    const long pid = fork();
#endif
    if (pid != 0) return pid > 0;
    setsid();  // (not closed with the game's terminal or its launcher)
    // (none of the game's files: a launcher waits for its log to be closed)
    const int null = open("/dev/null", O_RDWR);
    for (int fd = 0; fd < 3; ++fd) dup2(null, fd);
    for (int fd = 3; fd < 4096; ++fd) close(fd);
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, nullptr);
    char* const argv[] = {g_exe, nullptr};
#if defined(__linux__)
    execve("/proc/self/exe", argv, g_env);
#endif
    execve(g_exe, argv, g_env);
    _exit(127);
}

}  // namespace detail

void thread_start() {
#if !defined(RAC_CRASH_SANITIZED)
    static thread_local struct Alt {
        void* p = std::malloc(detail::kAltStack);
        bool set = false;
        ~Alt() {
            stack_t off{};
            off.ss_flags = SS_DISABLE;
            sigaltstack(&off, nullptr);
            std::free(p);
        }
    } alt;
    if (alt.p == nullptr || alt.set) return;
    alt.set = true;
    stack_t ss{};
    ss.ss_sp = alt.p;
    ss.ss_size = detail::kAltStack;
    sigaltstack(&ss, nullptr);
#endif
}

}  // namespace rac::crash
