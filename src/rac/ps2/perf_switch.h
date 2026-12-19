// rac/ps2/perf_switch.h: what the <prefix>PERF_* switches share: a switch's value, and the account of a dual mode (=2 by
// convention: both ways run, the faster one's result compared with the old one's field by field, the old one's used), printed at
// the end of a run. Host tooling, not a port. rac1's src/profiler/perf_switch.h (the same apart from names; docs/a5.md): its
// gs_emu form's gs_memory uses it, and the game's other users through its forwarder.
#ifndef RAC_PS2_PERF_SWITCH_H
#define RAC_PS2_PERF_SWITCH_H

#include <rac/ps2/ns.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace RAC_PS2_NS::perf {

// A switch's value: the environment variable's number, `def` when it is not set (read once by the caller: a function-local static).
inline int switch_value(const char* name, int def) {
    const char* e = std::getenv(name);
    return e == nullptr || *e == '\0' ? def : std::atoi(e);
}

// A dual mode's account: the comparisons made, those that found a difference, the first differences described. One thread at a
// time (the caller's).
struct DualCheck {
    uint64_t compared = 0, differing = 0;
    std::vector<std::string> notes;
    size_t max_notes = 10;
    // one comparison: true when `same`; else counted and `why` noted
    bool check(bool same, const std::string& why = {}) {
        ++compared;
        if (same) return true;
        ++differing;
        if (notes.size() < max_notes && !why.empty()) notes.push_back(why);
        return false;
    }
    // "[perf] <what> check: N <unit> compared, M differing" and the notes, one a line
    void report(const char* what, const char* unit) const {
        std::printf("[perf] %s check: %llu %s compared, %llu differing\n", what, static_cast<unsigned long long>(compared), unit, static_cast<unsigned long long>(differing));
        for (const std::string& n : notes) std::printf("[perf] %s check: %s\n", what, n.c_str());
    }
};

}  // namespace RAC_PS2_NS::perf

#endif  // RAC_PS2_PERF_SWITCH_H
