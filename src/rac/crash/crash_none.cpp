// A system without the module: nothing is installed. See crash.h.
#include "crash.h"

namespace rac::crash {
bool start(const Options&) { return false; }
void thread_start() {}
void set(Field, const char*) {}
void set_level(int) {}
void reason(const char*) {}
void closing() {}
std::filesystem::path report(const char*) { return {}; }
}  // namespace rac::crash
