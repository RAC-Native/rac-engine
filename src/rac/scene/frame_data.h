// rac/scene/frame_data.h: what a frame writes for its draws, piece by piece, in the slot's own buffers. A piece never moves once it is
// there: draws already recorded read it.
#pragma once

#include <rac/facade/gpu_device.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace rac::scene {

class FrameData {
public:
    FrameData(gpu::Device& device, int slots) : dev_(device), chunks_(static_cast<std::size_t>(slots)) {}
    ~FrameData() {  // (no frame running)
        for (const auto& of_slot : chunks_)
            for (const Chunk& c : of_slot) dev_.destroy(c.buffer);
    }
    FrameData(const FrameData&) = delete;
    FrameData& operator=(const FrameData&) = delete;

    // The slot's last frame is done: its pieces are forgotten
    void begin(int slot) {
        now_ = static_cast<std::size_t>(slot);
        std::vector<Chunk>& all = chunks_[now_];
        if (all.size() > 1) {  // (one that holds what they all did)
            std::uint64_t size = 0;
            for (const Chunk& c : all) size += c.buffer->size, dev_.destroy(c.buffer);
            all.clear();
            if (gpu::Buffer* b = dev_.make_buffer(gpu::BufferKind::Storage, size)) all.push_back({b, 0});
        }
        for (Chunk& c : all) c.used = 0;
    }
    struct Place {
        const gpu::Buffer* buffer = nullptr;  // null: out of memory
        std::uint32_t first = 0;              // counted in T from the buffer's start
    };
    template <class T>
    Place add(std::span<const T> data) {
        std::vector<Chunk>& all = chunks_[now_];
        const std::uint64_t want = data.size_bytes();
        const auto start = [](const Chunk& c) { return (c.used + sizeof(T) - 1) / sizeof(T) * sizeof(T); };
        if (all.empty() || start(all.back()) + want > all.back().buffer->size) {
            gpu::Buffer* b = dev_.make_buffer(gpu::BufferKind::Storage, std::max<std::uint64_t>((want + want / 2 + 3) / 4 * 4, 1 << 17));
            if (b == nullptr) return {};
            all.push_back({b, 0});
        }
        Chunk& c = all.back();
        const std::uint64_t at = start(c);
        if (want != 0) std::memcpy(c.buffer->ptr + at, data.data(), want), dev_.wrote(c.buffer, at, want);
        c.used = at + want;
        return {c.buffer, static_cast<std::uint32_t>(at / sizeof(T))};
    }

private:
    struct Chunk {
        gpu::Buffer* buffer = nullptr;
        std::uint64_t used = 0;
    };
    gpu::Device& dev_;
    std::vector<std::vector<Chunk>> chunks_;  // by slot
    std::size_t now_ = 0;
};

}  // namespace rac::scene
