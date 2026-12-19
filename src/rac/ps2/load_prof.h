// rac/ps2/load_prof.h: testing, <prefix>LOAD_PROF=1 prints the host's time of each step of a load ("[load] <what> <ms>"):
// a level's start (the host's copy of its files, the overlay, the game's level setup), a movie's open, the Vendor's stored
// picture. Host code: no game state. rac1's and rac3's runtime/kernel/load_prof.h (the same apart from names; docs/a5.md).
#ifndef RAC_PS2_LOAD_PROF_H
#define RAC_PS2_LOAD_PROF_H

#include <rac/ps2/ns.h>  // (and RAC_PS2_ENV_PREFIX, rac::ps2's public definition: the game's units include this header)

#include <chrono>
#include <cstdio>
#include <cstdlib>
#if defined(__WIIU__)
#include <cstdint>
#include <malloc.h>
#endif

namespace RAC_PS2_NS {

inline bool load_prof_on() {
    static const bool on = std::getenv(RAC_PS2_ENV_PREFIX "LOAD_PROF") != nullptr && std::atoi(std::getenv(RAC_PS2_ENV_PREFIX "LOAD_PROF")) != 0;
    return on;
}

#if defined(__WIIU__)
// orig: (host) the memory malloc holds, MB (rac1's Wii U: its heap is the whole of the app's memory there)
inline unsigned host_mem_mb() {
    const struct mallinfo mi = mallinfo();
    return static_cast<unsigned>(static_cast<uint32_t>(mi.uordblks) >> 20);
}

#endif
// orig: (host) a step's wall time, printed at the end of its scope
struct LoadProf {
    const char* what;
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    explicit LoadProf(const char* w) : what(w) {}
    double ms() const { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); }
    ~LoadProf() {
        if (load_prof_on()) std::printf("[load] %s %.1f ms\n", what, ms());
    }
};

}  // namespace RAC_PS2_NS

#endif
