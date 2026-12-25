// A host file's time in whole seconds of the system clock, and back, exactly.
//
// The files' clock and the system's count from different days. The usual way over, `t - file_clock::now() +
// system_clock::now()`, reads the two clocks one after the other: the nanoseconds between the readings stay in the result, so a
// time set to a whole second could come back as the second before. The days differ by a whole number of seconds (Linux, macOS,
// Windows), so the difference is measured once and rounded to it.
#ifndef RAC_PS2_CARD_HOST_TIME_H
#define RAC_PS2_CARD_HOST_TIME_H

#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>

namespace rac::ps2_card {

// The system clock's seconds at the files' clock's zero.
inline int64_t file_clock_zero() {
    static const int64_t zero = [] {
        using std::chrono::milliseconds;
        using File = std::filesystem::file_time_type;
        const auto sys = [] { return std::chrono::duration_cast<milliseconds>(std::chrono::system_clock::now().time_since_epoch()); };
        for (;;) {
            const milliseconds before = sys();
            const milliseconds file = std::chrono::duration_cast<milliseconds>(File::clock::now().time_since_epoch());
            const milliseconds after = sys();
            // (this thread put aside, or the clock set, between the readings: again)
            if (after < before || after - before > milliseconds(200)) continue;
            return static_cast<int64_t>(std::chrono::floor<std::chrono::seconds>(before - file + milliseconds(500)).count());
        }
    }();
    return zero;
}

inline std::time_t seconds_of(std::filesystem::file_time_type t) {
    return static_cast<std::time_t>(std::chrono::floor<std::chrono::seconds>(t.time_since_epoch()).count() + file_clock_zero());
}

inline std::filesystem::file_time_type file_time_of(std::time_t t) {
    using File = std::filesystem::file_time_type;
    return File(std::chrono::duration_cast<File::duration>(std::chrono::seconds(static_cast<int64_t>(t) - file_clock_zero())));
}

}  // namespace rac::ps2_card

#endif
