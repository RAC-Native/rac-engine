// Windows: the filter of the exceptions nobody handles. See crash.h. The crashed thread only wakes the reporter, a thread made at
// the start, and waits: its own stack may be the thing that ran out. The stack is walked with the system's unwinder, no DbgHelp.
#include "internal.h"

#include <rac/core/env.h>
#include <rac/platform/platform.h>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dxgi.h>
#include <psapi.h>

namespace rac::crash {

namespace detail {
void install_terminate();

namespace {

constexpr DWORD kGccThrow = 0x20474343;  // ("GCC": a C++ exception of GCC's or clang's)

HANDLE g_file = INVALID_HANDLE_VALUE;
char g_system[160], g_cpu[128];
wchar_t g_exe[2048];
std::vector<wchar_t> g_env;  // (the message process's environment: the report's path and whether to show it are put in at the crash)
constexpr std::size_t kEnvRoom = 2300;  // (in front of it, for those two)

HANDLE g_wake = nullptr, g_done = nullptr;
std::atomic<DWORD> g_owner{0};  // (the crashed thread, 0: none)
DWORD g_reporter = 0;
CONTEXT g_context;
Cause g_cause;

[[noreturn]] void end() {
    TerminateProcess(GetCurrentProcess(), 3);
    for (;;) Sleep(INFINITE);
}

// The module that holds `a`: its file and its place. (No loader lock is asked for: another thread may have crashed inside it)
struct Module {
    char name[256];
    std::uint64_t base;
};
bool module_at(std::uint64_t a, Module& m) {
    MEMORY_BASIC_INFORMATION i{};
    if (VirtualQuery(reinterpret_cast<const void*>(a), &i, sizeof i) == 0 || i.Type != MEM_IMAGE) return false;
    m.base = reinterpret_cast<std::uint64_t>(i.AllocationBase);
    static wchar_t w[1024];
    const DWORD n = GetMappedFileNameW(GetCurrentProcess(), i.AllocationBase, w, static_cast<DWORD>(sizeof w / sizeof w[0] - 1));
    w[n] = 0;
    const wchar_t* last = w;
    for (const wchar_t* p = w; *p != 0; ++p)
        if (*p == L'\\') last = p + 1;
    return WideCharToMultiByte(CP_UTF8, 0, last, -1, m.name, sizeof m.name, nullptr, nullptr) > 0 && m.name[0] != 0;
}

void frame(int index, std::uint64_t a) {
    static Module m;
    if (a != 0 && module_at(a, m)) {
        const bool own = m.base == reinterpret_cast<std::uint64_t>(GetModuleHandleW(nullptr));
        return frame_line(index, a, own ? g_program : m.name, a - m.base);
    }
    frame_line(index, a, nullptr, 0);
}

void walk(CONTEXT c) {
    Line().text("Call stack:").end();
#if defined(_M_X64) || defined(__x86_64__)
    for (int i = 0; i < 96; ++i) {
        frame(i, c.Rip);
        const DWORD64 sp = c.Rsp;
        DWORD64 base = 0;
        const PRUNTIME_FUNCTION f = c.Rip != 0 ? RtlLookupFunctionEntry(c.Rip, &base, nullptr) : nullptr;
        if (f != nullptr) {
            void* data = nullptr;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &data, &establisher, nullptr);
        } else {  // (a leaf, or a call to an address that is no code: the return address is on top)
            SIZE_T n = 0;
            if (ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(sp), &c.Rip, sizeof c.Rip, &n) == 0) return;
            c.Rsp += 8;
        }
        if (c.Rip == 0 || c.Rsp <= sp) return;
    }
#elif defined(_M_ARM64) || defined(__aarch64__)
    for (int i = 0; i < 96; ++i) {
        frame(i, c.Pc);
        const DWORD64 sp = c.Sp, pc = c.Pc;
        DWORD64 base = 0;
        const PRUNTIME_FUNCTION f = c.Pc != 0 ? RtlLookupFunctionEntry(c.Pc, &base, nullptr) : nullptr;
        if (f != nullptr) {
            void* data = nullptr;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Pc, f, &c, &data, &establisher, nullptr);
        } else {
            c.Pc = c.Lr;
        }
        if (c.Pc == 0 || (c.Sp <= sp && c.Pc == pc)) return;
    }
#endif
}

void registers_write(const CONTEXT& c) {
#if defined(_M_X64) || defined(__x86_64__)
    const struct {
        const char* name;
        DWORD64 v;
    } regs[] = {{"rip ", c.Rip}, {"rsp ", c.Rsp}, {"rbp ", c.Rbp}, {"rax ", c.Rax}, {"rbx ", c.Rbx}, {"rcx ", c.Rcx},
                {"rdx ", c.Rdx}, {"rsi ", c.Rsi}, {"rdi ", c.Rdi}, {"r8 ", c.R8},   {"r9 ", c.R9},   {"r10 ", c.R10},
                {"r11 ", c.R11}, {"r12 ", c.R12}, {"r13 ", c.R13}, {"r14 ", c.R14}, {"r15 ", c.R15}, {"flags ", c.EFlags}};
    Line l;
    int n = 0;
    for (const auto& r : regs) {
        l.text(n % 6 == 0 ? "Registers: " : ", ").text(r.name).hex(r.v);
        if (++n % 6 == 0) l.end();
    }
#elif defined(_M_ARM64) || defined(__aarch64__)
    Line().text("Registers: pc ").hex(c.Pc).text(", sp ").hex(c.Sp).text(", link ").hex(c.Lr).end();
#endif
}

DWORD WINAPI reporter(void*) {
    WaitForSingleObject(g_wake, INFINITE);
    write_report(g_cause, [] {
        registers_write(g_context);
        walk(g_context);
    });
    hand_over();
    SetEvent(g_done);
    end();
}

// The crashed thread's: the reporter does the work; when it does not come to an end, what is written is kept
[[noreturn]] void crashed(const Cause& c, const CONTEXT& at) {
    const DWORD me = GetCurrentThreadId();
    DWORD none = 0;
    if (!g_owner.compare_exchange_strong(none, me)) {
        if (me != g_reporter && me != none)
            for (;;) Sleep(INFINITE);  // (another thread's crash is being reported)
        Line().text("(the rest could not be read)").end();
        hand_over();
        end();
    }
    g_cause = c;
    g_context = at;
    SetEvent(g_wake);
    if (WaitForSingleObject(g_done, 20000) != WAIT_OBJECT_0) {
        Line().text("(the rest could not be read in time)").end();
        hand_over();
    }
    end();
}

LONG WINAPI on_exception(EXCEPTION_POINTERS* p) {
    const EXCEPTION_RECORD& r = *p->ExceptionRecord;
    // (a C++ exception nobody caught: back to the runtime, which calls std::terminate - its handler knows the exception's text)
    if (r.ExceptionCode == kGccThrow && (r.ExceptionFlags & EXCEPTION_NONCONTINUABLE) == 0) return EXCEPTION_CONTINUE_EXECUTION;
    static Cause c;  // (static: little of the stack may be left)
    c.code = r.ExceptionCode;
    switch (r.ExceptionCode) {
        case EXCEPTION_ACCESS_VIOLATION: {
            const ULONG_PTR how = r.NumberParameters > 1 ? r.ExceptionInformation[0] : 0;
            c.what = how == 1 ? "access violation, a write to memory that is not there"
                     : how == 8 ? "access violation, a call to an address that is no code"
                                : "access violation, a read of memory that is not there";
            c.has_address = r.NumberParameters > 1;
            if (c.has_address) c.address = r.ExceptionInformation[1];
            break;
        }
        case EXCEPTION_STACK_OVERFLOW: c.what = "stack overflow"; break;
        case EXCEPTION_ILLEGAL_INSTRUCTION: c.what = "an instruction that does not exist"; break;
        case EXCEPTION_INT_DIVIDE_BY_ZERO: c.what = "a division by zero"; break;
        case EXCEPTION_IN_PAGE_ERROR: c.what = "a file or the page file could not be read"; break;
        default: c.what = "an exception nobody handled"; break;
    }
    crashed(c, *p->ContextRecord);
}

void on_abort(int) {
    Cause c;
    c.what = "abort";
    CONTEXT here{};
    RtlCaptureContext(&here);
    crashed(c, here);
}

std::string narrow(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n > 0 ? n : 1), 0);
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    s.pop_back();
    return s;
}
std::wstring variable(const wchar_t* name) {
    const DWORD n = GetEnvironmentVariableW(name, nullptr, 0);
    if (n == 0) return {};
    std::wstring s(n, 0);
    s.resize(GetEnvironmentVariableW(name, s.data(), n));
    return s;
}
std::string registry(const wchar_t* key, const wchar_t* value) {
    wchar_t b[160] = {};
    DWORD n = sizeof b - sizeof b[0];
    return RegGetValueW(HKEY_LOCAL_MACHINE, key, value, RRF_RT_REG_SZ, nullptr, b, &n) == ERROR_SUCCESS ? narrow(b) : std::string();
}

}  // namespace

std::int64_t os_now() {
    FILETIME f{};
    GetSystemTimeAsFileTime(&f);
    return static_cast<std::int64_t>((static_cast<std::uint64_t>(f.dwHighDateTime) << 32 | f.dwLowDateTime) / 10000000u) - 11644473600ll;
}

bool os_open_report(const char* path) {
    static wchar_t w[2048];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, static_cast<int>(sizeof w / sizeof w[0])) == 0) return false;
    for (wchar_t* p = w + 1; *p != 0; ++p)
        if (*p == L'\\' || *p == L'/') {
            const wchar_t c = *p;
            *p = 0;
            CreateDirectoryW(w, nullptr);  // (there already: an error that says nothing)
            *p = c;
        }
    g_file = CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    return g_file != INVALID_HANDLE_VALUE;
}
void os_close_report() {
    if (g_file != INVALID_HANDLE_VALUE) CloseHandle(g_file);
    g_file = INVALID_HANDLE_VALUE;
}
void os_write(const char* s, std::size_t n) {
    for (const HANDLE h : {g_file, GetStdHandle(STD_ERROR_HANDLE)}) {
        DWORD w = 0;
        if (h != nullptr && h != INVALID_HANDLE_VALUE) WriteFile(h, s, static_cast<DWORD>(n), &w, nullptr);
    }
}

std::uint64_t os_thread_id() {
    const DWORD o = g_owner.load();
    return o != 0 ? o : GetCurrentThreadId();
}
void os_thread_name(char* out, std::size_t cap) {
    out[0] = 0;
    // (the description: Windows 10 1607's, looked for so that an older one still starts the game)
    using Get = HRESULT(WINAPI*)(HANDLE, PWSTR*);
    static const Get get = reinterpret_cast<Get>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription")));
    const HANDLE t = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(os_thread_id()));
    PWSTR w = nullptr;
    if (get != nullptr && t != nullptr && SUCCEEDED(get(t, &w)) && w != nullptr) WideCharToMultiByte(CP_UTF8, 0, w, -1, out, static_cast<int>(cap), nullptr, nullptr);
    if (t != nullptr) CloseHandle(t);
}

std::uint64_t os_memory() {
    PROCESS_MEMORY_COUNTERS m{};
    m.cb = sizeof m;
    return GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m) != 0 ? m.WorkingSetSize : 0;
}

void os_facts() {
    const wchar_t* const key = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    const std::string build = registry(key, L"CurrentBuildNumber");
    // (Windows 11 still calls itself 10 there: its builds start at 22000)
    std::snprintf(g_system, sizeof g_system, "Windows %s, build %.20s", std::atoi(build.c_str()) >= 22000 ? "11" : std::atoi(build.c_str()) >= 10240 ? "10" : "older than 10",
                  build.c_str());
    std::snprintf(g_cpu, sizeof g_cpu, "%s", registry(L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString").c_str());
}
void os_facts_write() {
    Line().text("System: ").text(g_system).end();
    if (g_cpu[0] != 0) Line().text("Processor: ").text(g_cpu).end();
}

// (DXGI's: the number the Direct3D 12 renderer writes in the log. dxgi.dll is asked for here alone: a game on OpenGL never loads it)
std::string os_driver(const std::string& card) {
    const HMODULE dll = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (dll == nullptr) return {};
    using Create = HRESULT(WINAPI*)(REFIID, void**);
    const auto create = reinterpret_cast<Create>(reinterpret_cast<void*>(GetProcAddress(dll, "CreateDXGIFactory1")));
    IDXGIFactory1* factory = nullptr;
    if (create == nullptr || FAILED(create(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return {};
    std::string version;
    IDXGIAdapter1* a = nullptr;
    for (UINT i = 0; version.empty() && SUCCEEDED(factory->EnumAdapters1(i, &a)); ++i) {
        DXGI_ADAPTER_DESC1 d{};
        char name[128] = {};  // (cut as Field::kGpu is)
        LARGE_INTEGER v{};
        if (SUCCEEDED(a->GetDesc1(&d)) && WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name, sizeof name - 1, nullptr, nullptr) > 0 && card == name &&
            SUCCEEDED(a->CheckInterfaceSupport(__uuidof(IDXGIDevice), &v)))
            version = std::to_string(HIWORD(v.HighPart)) + "." + std::to_string(LOWORD(v.HighPart)) + "." + std::to_string(HIWORD(v.LowPart)) + "." +
                      std::to_string(LOWORD(v.LowPart));
        a->Release();
    }
    factory->Release();
    return version;
}

void os_stack_here() {
    CONTEXT c{};
    RtlCaptureContext(&c);
    walk(c);
}

// ---- this run's file (last_run.cpp) ----

namespace {
HANDLE g_run = INVALID_HANDLE_VALUE;

// (the end asked for by the system: a console closed or Ctrl+C here, a log off or a shutdown below. The default end follows)
BOOL WINAPI on_console(DWORD) {
    run_closed();
    return FALSE;
}
LRESULT CALLBACK on_message(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_ENDSESSION && a != 0) run_closed();
    return DefWindowProcW(w, m, a, b);
}
// A window of its own, never shown: a program with windows is told of the session's end by a message alone, and the game's window is
// its library's. Not a message-only one, which is not told
DWORD WINAPI session_thread(void*) {
    WNDCLASSW c{};
    c.lpfnWndProc = on_message;
    c.hInstance = GetModuleHandleW(nullptr);
    c.lpszClassName = L"rac::crash session";
    if (RegisterClassW(&c) == 0 || CreateWindowExW(WS_EX_TOOLWINDOW, c.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, c.hInstance, nullptr) == nullptr) return 0;
    for (MSG m; GetMessageW(&m, nullptr, 0, 0) > 0;) DispatchMessageW(&m);
    return 0;
}
}  // namespace

// (no other process may write it while this one has it open: that is the lock)
bool os_run_open(const std::filesystem::path& path) {
    g_run = CreateFileW(path.c_str(), GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    return g_run != INVALID_HANDLE_VALUE;
}
void os_run_write(const char* word, std::size_t n) {
    if (g_run == INVALID_HANDLE_VALUE) return;
    OVERLAPPED at{};  // (the file's start)
    DWORD done = 0;
    WriteFile(g_run, word, static_cast<DWORD>(n), &done, &at);
}
void os_run_remove() {
    FILE_DISPOSITION_INFO gone{};
    gone.DeleteFile = TRUE;  // (with the handle, at the process's end)
    SetFileInformationByHandle(g_run, FileDispositionInfo, &gone, sizeof gone);
}
bool os_run_take(const std::filesystem::path& path, std::string* word) {
    const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    char b[32];
    DWORD n = 0;
    if (ReadFile(h, b, sizeof b, &n, nullptr) != 0) word->assign(b, n);
    CloseHandle(h);
    return true;
}
void os_run_end_hooks() {
    SetConsoleCtrlHandler(on_console, TRUE);
    if (const HANDLE t = CreateThread(nullptr, 64 * 1024, session_thread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr); t != nullptr) CloseHandle(t);
}
std::uint64_t os_process_id() { return GetCurrentProcessId(); }

void os_install() {
    const std::wstring home = variable(L"USERPROFILE");
    wchar_t brief[MAX_PATH] = {};  // (C:\Users\LONGNA~1, as %TEMP% has it)
    if (const DWORD n = GetShortPathNameW(home.c_str(), brief, MAX_PATH); n == 0 || n >= MAX_PATH) brief[0] = 0;
    const std::string h = narrow(home.c_str()), b = narrow(brief), user = narrow(variable(L"USERNAME").c_str());
    const char* const homes[] = {h.c_str(), b.c_str()};
    scrub_setup(homes, 2, user.c_str());

    std::wcsncpy(g_exe, platform::executable_path().c_str(), sizeof g_exe / sizeof g_exe[0] - 1);
    g_env.resize(kEnvRoom);
    // (the block: "A=1\0B=2\0\0"; the two of ours are written in front of the others at the crash, their room kept here)
    if (wchar_t* const all = GetEnvironmentStringsW(); all != nullptr) {
        const wchar_t* e = all;
        while (*e != 0) e += std::wcslen(e) + 1;
        g_env.insert(g_env.end(), static_cast<const wchar_t*>(all), e + 1);
        FreeEnvironmentStringsW(all);
    } else {
        g_env.push_back(0);
    }

    install_terminate();
#if !defined(RAC_CRASH_SANITIZED)
    g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    const HANDLE t = CreateThread(nullptr, 256 * 1024, reporter, nullptr, 0, &g_reporter);
    if (g_wake == nullptr || g_done == nullptr || t == nullptr) return;
    CloseHandle(t);
    // (no "has stopped working" window and no wait for Windows' own report, which kept a frozen fullscreen window on the screen)
    SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#if defined(_MSC_VER) || defined(_UCRT)  // (not in the old msvcrt.dll a MinGW-w64 built for it links: Debian's, Ubuntu's)
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    std::signal(SIGABRT, on_abort);
    SetUnhandledExceptionFilter(on_exception);
    thread_start();
#endif
}

bool os_spawn(const char* report) {
    // (the two of ours ending exactly where the others begin)
    static wchar_t w[2048];
    if (g_env.size() < kEnvRoom || MultiByteToWideChar(CP_UTF8, 0, report, -1, w, static_cast<int>(sizeof w / sizeof w[0])) == 0) return false;
    const wchar_t* const file = L"" RAC_ENV("CRASH_FILE") L"=";
    static wchar_t shown[] = L"" RAC_ENV("CRASH_SHOWN") L"=0";
    shown[std::size(shown) - 2] = static_cast<wchar_t>(g_shown[0]);
    const std::size_t nf = std::wcslen(file), nw = std::wcslen(w), ns = std::wcslen(shown);
    if (nf + nw + ns + 2 > kEnvRoom) return false;
    wchar_t* const at = g_env.data() + kEnvRoom - (nf + nw + 1 + ns + 1);
    std::memcpy(at, file, nf * sizeof(wchar_t));
    std::memcpy(at + nf, w, (nw + 1) * sizeof(wchar_t));
    std::memcpy(at + nf + nw + 1, shown, (ns + 1) * sizeof(wchar_t));
    static STARTUPINFOW si;
    si.cb = sizeof si;
    static PROCESS_INFORMATION pi;
    AllowSetForegroundWindow(ASFW_ANY);  // (the message may come in front of the other windows, as the game was)
    // (none of the game's handles: a launcher waits for its log to be closed; no console window)
    return CreateProcessW(g_exe, nullptr, nullptr, nullptr, FALSE, CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW, at, nullptr, &si, &pi) != 0;
}

}  // namespace detail

void thread_start() {
#if !defined(RAC_CRASH_SANITIZED)
    ULONG left = 64 * 1024;  // (kept for the filter when the stack overflows)
    SetThreadStackGuarantee(&left);
#endif
}

}  // namespace rac::crash
