#pragma once
// rac/platform/platform.h — the host's operating system, behind one small interface: the only place with POSIX (Linux,
// macOS) or Windows calls. Each function has a POSIX implementation (platform_posix.cpp), a Windows one
// (platform_win32.cpp) and a Wii U one (platform_wiiu.cpp: Cafe OS through wut, CMAKE_SYSTEM_NAME CafeOS); CMake compiles one set. The rest of a game's code calls these and stays standard C++.
//
// Host code: no game decision here. The game's description gives the folders' name (RAC_GAME_APP_NAME), the environment
// variables' prefix (RAC_ENV) and the coroutine's form (RAC_KNOB_COROUTINE; docs/DESIGN.md section 3).
// From src/platform/ of rac1-native-game native/1.0 c49b96ba (main 4b03be95 lacks 86c042a6's relaunch_self and
// set_environment(const char*, const char*)) and of rac3-native-game 508d412: the union of the two (docs/inventory.md
// "platform"): rac1's write_file_replace, memory_reserve / commit / discard / release, can_relaunch_self, relaunch_self,
// set_environment, its macOS paths and its hand-written coroutine switch (knob 1); rac3's set_thread_name and its threads'
// places on the cores (place_thread, placement_report). Moved here in stage A1 (docs/DESIGN.md section 7).

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace rac::platform {

// ---- The game frame's coroutine ----
// A second stack on the calling thread, switched to and from by hand. One per process, used by one thread at a time.
// POSIX: ucontext (RAC_KNOB_COROUTINE 0), or a hand-written switch on x86-64 and AArch64, ucontext elsewhere (1:
// rac/platform/ctx_switch.h). Windows: a fiber, resumed from the thread that started it (0) or from any thread (1: each
// resume makes its thread a fiber once; the coroutine goes back to whichever thread resumed it).

// Reserves the coroutine's stack, `bytes` (committed as it is touched, a guard below it). False when
// it cannot be had.
bool coroutine_create(std::size_t bytes);
// The next coroutine_resume runs `entry` from its start, with the calling thread's FPU modes (the
// rounding of docs/decisions.md, 11). Only when the coroutine is not suspended in coroutine_yield.
void coroutine_start(void (*entry)());
// Runs the coroutine until it yields or `entry` returns; then returns here.
void coroutine_resume();
// On the coroutine: back to coroutine_resume's caller; the next resume continues from here.
void coroutine_yield();
#if defined(__WIIU__)
// The coroutine's stack, [low, high), for a handler of the processor's faults or a look at how deep it went. False when there is none yet.
bool coroutine_stack(std::uintptr_t& low, std::uintptr_t& high);
#endif

// ---- Fibers: any number of stacks on the calling thread (RAC_KNOB_FIBERS 1 only: rac2's kernel's EE threads) ----
// The thread that calls fiber_switch first is the host fiber (fiber_host()). A fiber's `entry(arg)` must not return.
// POSIX: the hand-written switch on x86-64 and AArch64 (ctx_switch.h), ucontext elsewhere; each fiber starts with the FPU
// modes of the thread that switches to it first (the creating thread's on Windows), and keeps its own across switches.
// Windows: Win32 fibers. From rac2-native-game polish 9883cd7's src/platform/{platform.h, fiber_posix.cpp,
// platform_win32.cpp} (MIT, Copyright (c) 2026 rac2-native contributors: THIRD_PARTY_NOTICES.md).
struct Fiber;
Fiber* fiber_host();
// A fiber of `bytes` of stack (a guard below it) that will run entry(arg) from its start, with the calling thread's
// FPU modes, when first switched to. nullptr when the stack cannot be had.
Fiber* fiber_create(std::size_t bytes, void (*entry)(void*), void* arg);
void fiber_destroy(Fiber* f);  // (not the running one)
// Suspends the running fiber `from` and runs `to` (from its start, or where it was suspended).
void fiber_switch(Fiber* from, Fiber* to);

// ---- Files ----

// std::fopen on a path (on Windows a wide path, so any name works).
std::FILE* open_file(const std::filesystem::path& path, const char* mode);
// A file's written bytes put on the disk itself (fflush, then fsync / F_FULLFSYNC / _commit): a power cut after it keeps
// them. False on a failure.
bool sync_file(std::FILE* f);
// The file written whole: `n` bytes into `path`.tmp, on the disk (sync_file), then renamed over `path` (a crash, a power cut,
// a full disk or a failed write never leaves half a file: the old one stays). False on any failure.
inline bool write_file_replace(const std::filesystem::path& path, const void* data, std::size_t n) {
    std::filesystem::path tmp = path;
    tmp += ".tmp";
    std::FILE* f = open_file(tmp, "wb");
    if (f == nullptr) return false;
    const bool wrote = (n == 0 || std::fwrite(data, 1, n, f) == n) && sync_file(f);
    std::error_code ec;
    if (std::fclose(f) != 0 || !wrote) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
#if defined(__WIIU__)  // (the Wii U's file system does not rename over an existing file)
    std::filesystem::remove(path, ec);
    ec.clear();
#endif
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::error_code ec2;
        std::filesystem::remove(tmp, ec2);
        return false;
    }
    return true;
}
inline bool write_file_replace(const std::filesystem::path& path, const std::string& text) { return write_file_replace(path, text.data(), text.size()); }
// Reads up to `n` bytes at `offset` without moving a shared position (several threads read the same
// file at once). Returns the bytes read, 0 at the end, -1 on an error.
std::int64_t read_at(std::FILE* f, std::uint64_t offset, void* dst, std::size_t n);
// Slow storage (the Wii U's SD card: platform_wiiu.cpp; nothing elsewhere, inline so no other system's object changes):
// keep_in_memory: files read again and again (a level's sound banks) read whole into memory now, where there is room, their
// reads served from there; `group` (0..3) a set of them, its earlier files dropped. read_kept: `n` bytes at `offset` of such a
// file from memory (false: not kept, read it from the file). close_file: a file open_file opened, closed with the handles
// read_at opened beside it (std::fclose elsewhere). read_packed: a file of a folder packed whole (<folder>/files.pack and its
// index files.pack.txt), from the pack read once into memory (false: not packed, read the file). memory_left: the bytes the
// program may still allocate (0: not known).
#if defined(__WIIU__)
void keep_in_memory(int group, const std::vector<std::filesystem::path>& paths);
bool read_kept(const std::filesystem::path& path, std::uint64_t offset, void* dst, std::size_t n);
void close_file(std::FILE* f);
bool read_packed(const std::string& path, std::vector<std::uint8_t>& out);
std::uint64_t memory_left();
#else
inline void keep_in_memory(int, const std::vector<std::filesystem::path>&) {}
inline bool read_kept(const std::filesystem::path&, std::uint64_t, void*, std::size_t) { return false; }
inline void close_file(std::FILE* f) { std::fclose(f); }
inline bool read_packed(const std::string&, std::vector<std::uint8_t>&) { return false; }
inline std::uint64_t memory_left() { return 0; }
#endif
// A hint that these bytes are read soon (nothing where the system has no such hint).
void will_need(std::FILE* f, std::uint64_t offset, std::uint64_t bytes);
// The whole file mapped read-only into memory. False when it cannot be opened, is empty, or cannot be mapped.
bool map_file(const std::filesystem::path& path, const std::byte** data, std::size_t* size);
void unmap_file(const std::byte* data, std::size_t size);

// ---- Reserved memory ----

// `bytes` of address space reserved for a block that grows in place (the EE memory: 64 MB, more for a custom-level
// session). Nothing is usable until committed. nullptr when it cannot be had.
void* memory_reserve(std::size_t bytes);
// [0, bytes) of a reserved block usable, read and written as zeros until written. The pages cost memory only once touched
// (POSIX: an anonymous mapping, demand-zero; Windows: committed pages, demand-zero). False when it cannot be had.
bool memory_commit(void* base, std::size_t bytes);
// [from, to) of a committed block given back: zeros again when next used (still committed on POSIX; decommitted on
// Windows, committed again by the next memory_commit).
void memory_discard(void* base, std::size_t from, std::size_t to);
void memory_release(void* base, std::size_t bytes);

// ---- The player's folders ----

// The settings' folder (the game's own, RAC_GAME_APP_NAME): $XDG_CONFIG_HOME/<app>, else ~/.config/<app>;
// macOS: ~/Library/Application Support/<app>; Windows: %APPDATA%\<app>. Empty when there is none (the callers then use the working directory).
std::filesystem::path config_dir();
// The data's folder (the memory card): $XDG_DATA_HOME/<app>, else ~/.local/share/<app>;
// macOS: the settings' folder; Windows: %APPDATA%\<app>. Empty when there is none.
std::filesystem::path data_dir();
// This program's own file (empty when unknown).
std::filesystem::path executable_path();
// The system's language for the user, as a lowercase ISO 639-1 code ("en", "fr", "it" ...); empty when unknown.
// Linux: $LC_ALL, $LC_MESSAGES, $LANG (in that order); Windows: the user's default locale.
std::string system_language();

// ---- Processes and the environment ----

// Runs a program (looked up in PATH) with `args` (args[0] the program), its standard output
// discarded, and waits for it. Its exit code; -1 when it could not be started or did not exit.
int run_quiet(const std::vector<std::string>& args);
// Starts the setup in update mode (`args`, in `cwd`) as the game quits: on Linux, replaces this
// process (execvp); on Windows, starts a new console process so this executable can exit before the
// setup replaces it.
void launch_updater(const std::vector<std::string>& args, const std::filesystem::path& cwd);
// The game process started again with the arguments and environment it has (the GPU / Renderer rows' Restart now, after the
// game's clean shutdown): can_relaunch_self says before the shutdown whether this program's file is known; relaunch_self then
// does it - POSIX: execv of that file (it returns only when that failed); Windows: CreateProcessW with the same command line and
// working directory (it returns true once started: the caller ends the process)
bool can_relaunch_self(int argc, char** argv);
bool relaunch_self(int argc, char** argv);
// An environment variable set (the restarted game's <PREFIX>RELAUNCHED marker)
void set_environment(const char* name, const char* value);
// The Python interpreter's name for run_quiet: python3; Windows: $<PREFIX>PYTHON (RAC_ENV("PYTHON")) (the setup sets it), else python.
// (<PREFIX>: the game's RAC_GAME_ENV_PREFIX, RAC1_, RAC3_ ...)
std::string python_program();
// The names of the environment's variables that start with `prefix`.
std::vector<std::string> environment_names(const char* prefix);
// Removes a variable from the environment.
void unset_environment(const char* name);
// Sets a variable in the environment (the child processes started after it see it too).
void set_environment(const char* name, const std::string& value);
// A variable that holds a path; none when it is not set or empty. On Windows read as the system keeps it (wide characters), so a
// folder with an accent is right whatever the program's code page. (Inline: no game's object changes until it calls it.)
inline std::optional<std::filesystem::path> environment_path(const char* name) {
#if defined(_WIN32)
    const wchar_t* v = _wgetenv(std::filesystem::path(name).c_str());
#else
    const char* v = std::getenv(name);
#endif
    if (v == nullptr || *v == 0) return std::nullopt;
    return std::filesystem::path(v);
}

// ---- Threads, time ----

// The system's id of the calling thread (Linux: gettid; Windows: GetCurrentThreadId).
std::uint64_t thread_id();
// The calling thread's name (at most 15 characters; for the debuggers and the sampling profiler). RAC_KNOB_THREAD_NAMES 1
// (rac2's): a longer name cut to 15 on Linux (not refused), the thread's description on Windows (none with 0)
void set_thread_name(const char* name);
// The calling thread's CPU time, in milliseconds.
double thread_cpu_ms();
// `t` as the local time (localtime_r). False on an error.
bool local_time(std::time_t t, std::tm* out);
// `t` as UTC (gmtime_r; rac2's). False on an error. (Inline: no game's object changes until it calls it.)
inline bool utc_time(std::time_t t, std::tm* out) {
#if defined(_WIN32)
    return gmtime_s(out, &t) == 0;
#else
    return gmtime_r(&t, out) != nullptr;
#endif
}

// ---- The host's threads on the CPU's cores (rac3's M39) ----
// What a thread of the host does, for its place on the cores.
enum class ThreadKind { Main, Game, Sink, Skin, Scene, Helper, Jobs, Release, Iop, Other };
// The calling thread kept on the logical CPUs its kind is given, where the CPU has cores of two kinds (a "fast" set at least four
// cores, every other core's top clock more than 15 % under it: a "dense" set): <PREFIX>PERF_AFFINITY=0 none (the system's scheduler places every thread, as
// before); =1 the default map; <PREFIX>PERF_AFFINITY_MAP (testing) a map of its own, `kind=set,...` (kinds main game sink skin scene
// helper jobs release iop other; sets F the fast cores, F1 one logical CPU of each fast core, D / D1 the same of the dense cores,
// A all; with RAC_KNOB_AFFINITY_SPARE 1 also Fs / F1s, the fast cores but the last, and =2 the default map on Fs). Each set within the CPUs the process was started on. Nothing pinned where the cores are of one kind (the same clocks on
// two L3s too), the fast cores fewer than four or the system does not say (the clocks missing): a line on stderr says which. Every thread of the host calls it as it starts (a thread
// inherits its creator's CPUs; each kind's own set is put explicitly, the "all" set too). Windows, macOS: nothing.
void place_thread(ThreadKind kind);
// (testing, <PREFIX>AFFINITY_REPORT=<seconds>) where each of the process's threads ran, from that many seconds after the start
// (a sampler of /proc/self/task, every 20 ms): its CPU time on each set of cores, its moves between them; at exit (stderr)
void placement_report();

// ---- The process's resources (a debug menu's profiler) ----

// The process's memory in bytes: resident now, its peak, the address space (0 where unknown).
// Linux: /proc/self/status (VmRSS, VmHWM, VmSize); Windows: GetProcessMemoryInfo (working set, its peak, the commit).
struct ProcessMemory {
    std::uint64_t resident = 0, resident_peak = 0, virtual_size = 0;
};
bool process_memory(ProcessMemory* out);
// The CPU time of the whole process (every thread, user + system) in milliseconds; the logical processors.
double process_cpu_ms();
int cpu_count();
// The process's threads: the system's id, its name where the system keeps one (Linux: comm; Windows: the
// thread's description), its CPU time so far in milliseconds. False when they cannot be listed.
struct ThreadTime {
    std::uint64_t tid = 0;
    std::string name;
    double cpu_ms = 0.0;
};
bool process_threads(std::vector<ThreadTime>* out);
// The GPU as the kernel's driver accounts it for this process (Linux DRM: /proc/self/fdinfo's drm-* keys, the
// device's sysfs mem_info_*), in bytes / milliseconds; ok = false where there is no such accounting (Windows: the
// profiler falls back on the GL driver's own extensions).
struct GpuClientInfo {
    bool ok = false;
    std::string driver;                           // "amdgpu", "i915", "xe", ...
    std::uint64_t vram = 0, gtt = 0;              // this process's buffers resident in VRAM / in system memory mapped for the GPU
    double engine_ms = -1.0;                      // this process's GPU time so far on the gfx engine (cumulative; -1 when not given)
    std::uint64_t vram_total = 0, vram_used = 0;  // the device's, every process (0 when unknown)
    std::uint64_t gtt_total = 0, gtt_used = 0;
};
bool gpu_client_info(GpuClientInfo* out);

// ---- The process's host settings ----

// At the game's start: Windows: the console's QuickEdit mode turned off (with it, a click in the console's window
// starts a text selection, and while one is up every write to the console waits: the game's thread, which logs, stops
// there - the game frozen until the selection ends) and the system timer's period set to 1 ms (a sleep wakes up to
// 15.6 ms late otherwise: the frame pacing's wait and a host frame's wait for the next game frame overslept, the
// frames' timing uneven). Nothing on Linux. process_end puts both back (the console's mode for the shell it belongs to).
void process_begin();
void process_end();

// ---- Debugging ----

// The calling thread's call stack (up to `frames` return addresses) printed on stderr; nothing where
// it is not supported.
void print_backtrace(int frames);
// The calling thread's call stack kept (up to `max` return addresses, the count returned) to print later with
// print_backtrace_frames, as print_backtrace prints its own; 0 where it is not supported.
int capture_backtrace(void** frames, int max);
void print_backtrace_frames(void* const* frames, int count);

}  // namespace rac::platform
