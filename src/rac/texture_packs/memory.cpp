#include "memory.h"
#include <algorithm>
#include <cstdio>
#include <mutex>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace rac::packs {
namespace {
std::mutex guard;
void* current = nullptr;
Query probe = nullptr;
}
void set_query(void* device, Query query) {
    std::lock_guard lock(guard);
    current = device;
    probe = query;
}
void clear_query(void* device) {
    std::lock_guard lock(guard);
    if (device == current) probe = nullptr;
}
Memory memory() {
#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))
    std::lock_guard lock(guard);
    if (probe) return probe(current);
#endif
    return {};
}
std::uint64_t available_ram() {
#ifdef _WIN32
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof(m);
    if (GlobalMemoryStatusEx(&m)) return m.ullAvailPhys;
#elif defined(__linux__) && !defined(__ANDROID__)
    if (FILE* f = std::fopen("/proc/meminfo", "r")) {
        char line[160];
        unsigned long long kb = 0;
        while (std::fgets(line, sizeof(line), f))
            if (std::sscanf(line, "MemAvailable: %llu", &kb) == 1) break;
        std::fclose(f);
        return kb * 1024;
    }
#endif
    return 0;
}
std::size_t allowance(Memory gpu, std::uint64_t ram) {
    // Leave room for the rest of the scene, staging, decoded pixels and a level transition.
    // On UMA the GPU copy also comes from system memory. Never add the two pools.
    auto bytes = std::min(gpu.total / 4, gpu.free / 3);
    if (ram && ram < (512u << 20)) return 0; // one large decode plus staging must still fit
    if (ram) bytes = std::min(bytes, ram / (gpu.shared ? 16 : 10));
    return static_cast<std::size_t>(std::min<std::uint64_t>(bytes, SIZE_MAX / 4));
}
} // namespace rac::packs
