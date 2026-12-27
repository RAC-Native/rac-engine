// How the run before this one ended: see crash.h. Each run that is noted keeps a small file of its own open and locked in
// <settings>/running/, and removes it when it ends. A file nobody has locked is a run that ended without saying so.
#include "internal.h"

#include <rac/core/env.h>
#include <rac/platform/platform.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <string>
#include <system_error>

namespace rac::crash {
namespace detail {

namespace {
// (one length, so that a word written over another needs no cut)
constexpr char kRunning[] = "running  ", kCrashed[] = "crashed  ", kAsking[] = "asking   ", kClosed[] = "closed   ";
constexpr std::size_t kWord = sizeof kRunning - 1;
std::atomic<bool> g_noted{false}, g_kept{false}, g_asks{false};
}  // namespace

void run_crashed() {
    if (g_noted.load() && !g_asks.load()) os_run_write(kCrashed, kWord);
}
void run_closed() {
    if (g_kept.load() || !g_noted.exchange(false)) return;
    os_run_write(kClosed, kWord);  // (said first: a removal may be refused)
    os_run_remove();
}

}  // namespace detail

using namespace detail;

LastRun last_run() {
    if (g_noted.load()) return LastRun::kClosed;
    const std::filesystem::path config = platform::config_dir();
    if (config.empty()) return LastRun::kClosed;
    std::error_code ec;
    // (the Vulkan safety net's markers, rac/vk/vk_safety.h: they stayed until the Renderer row was chosen again, so an old one says nothing)
    for (const char* old : {"vk_start_pending", "vk_failed"}) std::filesystem::remove(config / old, ec);

    LastRun last = LastRun::kClosed;
    const std::filesystem::path dir = config / "running";
    std::filesystem::create_directories(dir, ec);
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::string word;
        if (it->path().extension() != ".run" || !os_run_take(it->path(), &word)) continue;  // (still running: another window of the game)
        if (word.empty()) {  // (a run between making its file and locking it, or the disk was full)
            std::error_code age;
            const auto made = std::filesystem::last_write_time(it->path(), age);
            if (!age && std::filesystem::file_time_type::clock::now() - made < std::chrono::minutes(1)) continue;
        }
        if (word == kCrashed) last = LastRun::kCrashed;
        else if (word == kRunning && last == LastRun::kClosed) last = LastRun::kStopped;
        std::error_code gone;
        std::filesystem::remove(it->path(), gone);
    }
    if (!os_run_open(dir / (std::to_string(os_now()) + "-" + std::to_string(os_process_id()) + ".run"))) return last;
    os_run_write(kRunning, kWord);
    g_noted.store(true);
    std::atexit(run_closed);  // (a run that ends through exit(), or main's return, says why itself)
    os_run_end_hooks();
    return last;
}

void asking(bool on) {
    g_asks.store(on);
    if (g_noted.load()) os_run_write(on ? kAsking : kRunning, kWord);
}

void not_answered(LastRun last) {
    if (!g_noted.load()) return;
    os_run_write(last == LastRun::kCrashed ? kCrashed : last == LastRun::kStopped ? kRunning : kClosed, kWord);
    g_kept.store(true);
}

}  // namespace rac::crash
