// (tests/sound/streams_test.cpp, speed_test.cpp: the games' streams and driver without their memory)
#pragma once
#include <cstdint>
template <class T> void ee_write(std::uint32_t, T) {}
template <class T> T ee_read(std::uint32_t) { return T{}; }
