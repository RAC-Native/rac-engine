#pragma once
// Between the module's own files. What runs in a crashed process (crashed()) allocates nothing, takes no lock and uses static storage only.
#include "crash.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#if defined(__has_feature)  // (clang's word for the sanitizers; GCC's are __SANITIZE_ADDRESS__, __SANITIZE_THREAD__)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer)
#define RAC_CRASH_SANITIZED 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define RAC_CRASH_SANITIZED 1
#endif

namespace rac::crash::detail {

// ---- crash.cpp ----

// A line of the report: built, its personal parts taken out, written to the file and to stderr.
class Line {
public:
    Line& text(const char* s);
    Line& dec(std::int64_t v);
    Line& hex(std::uint64_t v);
    Line& two(int v);  // (two digits)
    void end();

private:
    std::size_t n_ = 0;
    char b_[1024];
};
// The parts of `in` that name the user replaced (their folder "~", their name in a path "<user>"). `out` has `cap` bytes.
void scrub(const char* in, char* out, std::size_t cap);
void scrub_setup(const char* const* homes, int n_homes, const char* user);

// One address of the call stack as "  #3 name+0x12ab" (`module` a path or a name, its last part kept).
void frame_line(int index, std::uint64_t address, const char* module, std::uint64_t offset, const char* symbol = nullptr);

struct Cause {
    const char* what = nullptr;    // "SIGSEGV", "access violation"
    std::uint64_t code = 0;        // (Windows' exception code; 0: none)
    bool has_address = false;      // (the address the crash was about)
    std::uint64_t address = 0;
};
// The whole report. `stack` writes the registers and the frames.
void write_report(const Cause& c, void (*stack)());
// The process that finishes the report and shows the message started (once).
void hand_over();
extern bool g_message;         // Options::message, and no CRASH_MESSAGE=0
extern char g_shown[2];        // what CRASH_SHOWN is given: "0" no message, "1" a crash's, "2" a lost graphics card's
extern const char* g_program;  // the program's file name, as frame_line writes it

// ---- crash_posix.cpp / crash_win32.cpp ----
void os_install();
void os_facts();                    // (before a crash: the system's, the processor's lines kept)
void os_facts_write();
std::int64_t os_now();              // seconds since 1970
bool os_open_report(const char* path);  // UTF-8; its folder made
void os_close_report();
void os_write(const char* s, std::size_t n);  // to the report, if open, and stderr
void os_thread_name(char* out, std::size_t cap);
std::uint64_t os_thread_id();
std::uint64_t os_memory();          // the process's resident bytes, 0 unknown
bool os_spawn(const char* report);  // this program again, with CRASH_FILE=<report>; false: not started
std::string os_driver(const std::string& card);  // (not in a crash) the version of the driver of the graphics card with this name, "" when not known
void os_stack_here();               // the calling thread's frames (report())

// (this run's file, last_run.cpp's. Open and locked until the process ends; the write is system calls only)
bool os_run_open(const std::filesystem::path& path);
void os_run_write(const char* word, std::size_t n);
void os_run_remove();
bool os_run_take(const std::filesystem::path& path, std::string* word);  // another run's: false while it runs
void os_run_end_hooks();            // run_closed() when the system asks the process to end
std::uint64_t os_process_id();

// ---- last_run.cpp ----
void run_crashed();  // (in a crash)
void run_closed();   // (in a signal's handler too)

// ---- symbols.cpp ----
struct Symbol {
    std::uint64_t offset, size;  // (size 0: to the next one)
    std::string name;
};
// The function of `file` (an ELF or PE program with its symbol table) at each offset, "" when not known
std::vector<Symbol> symbols(const std::filesystem::path& file, const std::vector<std::uint64_t>& offsets);

// ---- message.cpp ----
std::string message_text(const std::string& language, const char* title, const std::string& path, const char* url, bool device_lost);
bool message_possible();  // there is a screen and a program to show it with
void message_show(const char* title, const std::string& text, const std::filesystem::path& report, const std::string& language);

}  // namespace rac::crash::detail
