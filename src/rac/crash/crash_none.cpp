// A system without the module: nothing is installed. See crash.h.
#include "crash.h"

#include <cstdlib>

namespace rac::crash {
bool start(const Options&) { return false; }
void thread_start() {}
void set(Field, const char*) {}
void set_level(int) {}
void reason(const char*) {}
void device_lost(const char*) { std::abort(); }
void closing() {}
std::filesystem::path report(const char*) { return {}; }
LastRun last_run() { return LastRun::kClosed; }
void asking(bool) {}
void not_answered(LastRun) {}
}  // namespace rac::crash
