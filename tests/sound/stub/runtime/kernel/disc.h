#pragma once
#include <cstdint>
namespace RAC_PS2_NS {
bool disc_read(std::uint32_t lba, std::uint32_t sectors, void* dst);
bool disc_read_ee(std::uint32_t ee_dst, std::uint32_t lba, std::uint32_t sectors);
}  // namespace RAC_PS2_NS
