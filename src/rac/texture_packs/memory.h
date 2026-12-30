#pragma once
#include <cstddef>
#include <cstdint>

namespace rac::packs {
// Bytes. A zero total means that the driver cannot tell us. Zero free is real pressure.
struct Memory {
    std::uint64_t total = 0, free = 0;
    bool shared = false;
};
using Query = Memory (*)(void*);
void set_query(void* device, Query query);
void clear_query(void* device);
Memory memory();
std::size_t allowance(Memory gpu, std::uint64_t ram);
std::uint64_t available_ram();
} // namespace rac::packs
