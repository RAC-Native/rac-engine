// What ee_memory.cpp calls of the platform and the guard, for tests/ps2/run.sh. The reserved memory as Windows gives it, stricter
// than Linux's: what is not committed faults, and so does the page after the reservation.
#include <sys/mman.h>

#include <cstddef>
#include <cstdint>

namespace rac::platform {
namespace {
constexpr std::size_t kPage = 4096;
std::size_t pages(std::size_t n) { return (n + kPage - 1) & ~(kPage - 1); }
}  // namespace
void* memory_reserve(std::size_t bytes) {
    void* p = mmap(nullptr, pages(bytes) + kPage, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    return p == MAP_FAILED ? nullptr : p;
}
bool memory_commit(void* base, std::size_t bytes) { return mprotect(base, pages(bytes), PROT_READ | PROT_WRITE) == 0; }
void memory_discard(void* base, std::size_t from, std::size_t to) {
    if (to > from) mmap(static_cast<char*>(base) + from, pages(to - from), PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED | MAP_NORESERVE, -1, 0);
}
void memory_release(void* base, std::size_t bytes) { munmap(base, pages(bytes) + kPage); }
void print_backtrace(int) {}
int capture_backtrace(void**, int) { return 0; }
void print_backtrace_frames(void* const*, int) {}
}  // namespace rac::platform
namespace rac::verify {
enum class GuardAccess : std::uint8_t;
void guard_access(std::uint32_t, std::uint32_t, GuardAccess, const void*, const void*) {}
}  // namespace rac::verify
