// tests/platform: what its programs count with
#pragma once
#include <cstdio>

inline int g_failed = 0;
#define CHECK(x) ((x) ? void(0) : void((std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x), ++g_failed)))
inline int finished(const char* what) {
    std::printf("%s: %s\n", what, g_failed == 0 ? "ok" : "FAILED");
    return g_failed != 0;
}
