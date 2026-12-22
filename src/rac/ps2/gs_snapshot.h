#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <span>
#include <utility>
#include <vector>

namespace rac::ps2 {

// A private screen owns the bytes AND the state of a partially received
// upload. Exchange only after the backend has joined its readers and writers.
// The live allocation stays at the same address. Each GS form supplies its
// own transfer registers and cache invalidation scheme.
template<class Transfer>
class GsSnapshot {
public:
    GsSnapshot() = default;
    GsSnapshot(std::vector<uint8_t> bytes, Transfer transfer)
        : bytes_(std::move(bytes)), transfer_(std::move(transfer)) {}

    template<class Changed, class ExchangeTransfer>
    bool exchange(std::span<uint8_t> live, Changed changed, ExchangeTransfer exchange_transfer) {
        if (live.empty() || live.size() != bytes_.size()) return false;
        constexpr std::size_t block = 256;  // one GS block
        for (std::size_t i = 0; i < live.size(); i += block) {
            const auto n = std::min(block, live.size() - i);
            auto* here = live.data() + i;
            auto* there = bytes_.data() + i;
            if (!std::memcmp(here, there, n)) continue;
            std::swap_ranges(here, here + n, there);
            changed(i, n);
        }
        exchange_transfer(transfer_);
        return true;
    }

private:
    std::vector<uint8_t> bytes_;
    Transfer transfer_{};
};

}  // namespace rac::ps2
