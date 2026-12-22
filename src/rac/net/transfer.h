// Optional, per-recipient application flow control over ordered reliable blocks.
// Acknowledgement is end-to-end (also through a relay). The endpoint only
// sees a small window of bulk traffic, leaving room for decision messages.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace rac::net {
struct TransferWindow {
    static constexpr size_t limit = 128u << 20;
    static constexpr size_t chunk = 48u << 10;
    static constexpr size_t window = 4 * chunk;
    std::vector<uint8_t> bytes;
    size_t sent = 0, acked = 0;
    template<class Send> bool pump(Send send) {
        if (bytes.empty() || bytes.size() > limit) return false;
        while (sent < bytes.size() && sent - acked < window) {
            const size_t n = std::min(bytes.size() - sent, chunk);
            if (!send(sent, bytes.data() + sent, n)) return false;
            sent += n;
        }
        return true;
    }
    bool acknowledge(size_t end) {
        if (end > sent || (end != bytes.size() && end % chunk)) return false;
        acked = std::max(acked, end);
        return true;
    }
};

struct TransferBuffer {
    size_t total = 0;
    std::vector<uint8_t> bytes;
    bool append(size_t size, size_t offset, const uint8_t* src, size_t n) {
        if (!size || size > TransferWindow::limit || (total && total != size) || offset != bytes.size() ||
            offset >= size || !src || n != std::min(TransferWindow::chunk, size - offset)) return false;
        total = size;
        bytes.insert(bytes.end(), src, src + n);
        return true;
    }
    bool complete() const { return total && bytes.size() == total; }
};
}  // namespace rac::net
