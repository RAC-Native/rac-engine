// What the packets' readers share (tie_class.cpp, shrub_class.cpp, terrain.cpp). Not for others.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace rac::formats {

struct PacketBytes {
    std::span<const std::uint8_t> b;
    bool good = true;  // false: something past the end was asked for (read as 0)
    template <class T>
    T at(std::size_t a) {
        T v{};
        if (a > b.size() || sizeof v > b.size() - a) good = false;
        else std::memcpy(&v, b.data() + a, sizeof v);
        return v;
    }
    template <class T>
    std::array<T, 3> three(std::size_t a) { return {at<T>(a), at<T>(a + sizeof(T)), at<T>(a + 2 * sizeof(T))}; }
};

}  // namespace rac::formats
