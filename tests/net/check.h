#pragma once
// A minimal check for rac::net's tests: CHECK(cond) prints the place and counts the failure; main returns finish().
#include <cstdio>
#include <cstdlib>

inline int& check_failures() {
    static int n = 0;
    return n;
}
#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++check_failures();                                                     \
        }                                                                           \
    } while (0)
inline int finish(const char* name) {
    if (check_failures()) {
        std::fprintf(stderr, "%s: %d failure(s)\n", name, check_failures());
        return 1;
    }
    std::printf("%s: ok\n", name);
    return 0;
}
