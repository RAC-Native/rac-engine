// (tests/sound/own_line_test.cpp: the driver's command server with a small memory of the game's)
#pragma once
#include <cstdint>
#include <cstring>
inline std::uint8_t g_ee[0x10000];
template <class T> void ee_write(std::uint32_t at, T v) { std::memcpy(g_ee + at % (sizeof g_ee - sizeof v), &v, sizeof v); }
template <class T> T ee_read(std::uint32_t at) {
    T v;
    std::memcpy(&v, g_ee + at % (sizeof g_ee - sizeof v), sizeof v);
    return v;
}
