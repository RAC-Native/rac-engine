#pragma once
// An indexed draw only ever reads inside its index buffer. Radeon RX 5000 (GFX10) can hang, and take the desktop with it, on an
// indexed draw with nothing left in its index buffer; Vulkan drivers guard the draws whose first index they are given, but cannot
// see an indirect draw's. The gpu::Device's back ends refuse such draws themselves (gpu_device.h); a game that records its own
// vkCmdDrawIndexedIndirect passes the commands through refuse_indexed_commands before it copies them where the GPU reads them.
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace rac::gpu {

// `have`: how many indices the draw may read (those written this frame, when the buffer is larger)
constexpr bool index_range_ok(std::uint32_t first, std::uint32_t count, std::uint64_t have) {
    return static_cast<std::uint64_t>(first) + count <= have;
}

// `n` commands of `stride` bytes, each starting with VkDrawIndexedIndirectCommand's five words (glMultiDrawElementsIndirect's are
// the same): those reading past `have` indices are emptied (no indices, no instances, first index 0), the others left alone.
// Returns how many were emptied; `bad` (when given) the first one's place.
inline std::size_t refuse_indexed_commands(void* cmds, std::size_t n, std::size_t stride, std::uint64_t have, std::size_t* bad = nullptr) {
    std::size_t refused = 0;
    auto* p = static_cast<unsigned char*>(cmds);
    for (std::size_t i = 0; i < n; ++i, p += stride) {
        std::uint32_t w[3];  // indexCount, instanceCount, firstIndex
        std::memcpy(w, p, sizeof w);
        if (w[0] == 0 || w[1] == 0 || index_range_ok(w[2], w[0], have)) continue;
        if (refused++ == 0 && bad != nullptr) *bad = i;
        w[0] = w[1] = w[2] = 0;
        std::memcpy(p, w, sizeof w);
    }
    return refused;
}

}  // namespace rac::gpu
