// tests/ps2/forms: what each test counts with
#pragma once

#include <cstdio>

inline int g_bad = 0;
inline bool check(bool ok, const char* what) {
    if (!ok) std::printf("  FAILED: %s\n", what), ++g_bad;
    return ok;
}
inline int done(const char* test) {
    std::printf("[%s] %s\n", test, g_bad == 0 ? "ok" : "FAILED");
    return g_bad != 0;
}
