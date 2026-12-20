// rac::world's Facts (facts.h; docs/world.md).
#include "facts.h"

#include <algorithm>

namespace rac::world {

Facts::Facts(std::vector<Row> rows) : rows_(std::move(rows)) {
    if (rows_.empty() || rows_.size() > 0xffff) error_ = "rows: 1 .. 65535";
    size_t total = 0;
    for (const Row& r : rows_) {
        offset_.push_back(total);
        if (r.words == 0 || r.levels == 0 || (r.base & 3) || (r.live & 3) || (r.stride & 3))
            error_ = "row " + r.name + ": words and levels from 1, addresses and stride 4-aligned";
        else if (r.stride == 0 && r.levels != 1)
            error_ = "row " + r.name + ": one slice (stride 0) is one level";
        else if (r.stride != 0 && r.stride < r.words * 4)
            error_ = "row " + r.name + ": slices overlap (stride < words * 4)";
        else if (r.stride == 0 && r.live)
            error_ = "row " + r.name + ": a global row has no working copy";
        else if (uint64_t(r.levels) * r.words > 0xffffffffu)
            error_ = "row " + r.name + ": too many words";
        total += size_t(r.levels) * r.words;
    }
    shadow_.assign(total, 0);
}

uint32_t Facts::save_address(const Row& r, uint16_t level, uint32_t word) const {
    return r.base + uint32_t(level) * r.stride + word * 4;
}

bool Facts::loaded(const Row& r, uint16_t level) const {
    return level_ >= 0 && r.stride != 0 && level == level_;
}

uint32_t Facts::read(const Memory& memory, const Row& r, uint16_t level, uint32_t word) const {
    if (r.live && loaded(r, level)) return memory.load(r.live + word * 4);
    return memory.load(save_address(r, level, word));
}

void Facts::write(Memory& memory, uint16_t row, uint16_t level, uint32_t word, uint32_t value) {
    const Row& r = rows_[row];
    memory.store(save_address(r, level, word), value);
    if (r.live && loaded(r, level)) memory.store(r.live + word * 4, value);
    shadow_[at(row, level, word)] = value;
}

void Facts::rebase(const Memory& memory) {
    if (!valid()) return;
    pending_.clear();
    for (uint16_t i = 0; i < rows_.size(); ++i)
        for (uint16_t l = 0; l < rows_[i].levels; ++l)
            for (uint32_t w = 0; w < rows_[i].words; ++w) shadow_[at(i, l, w)] = read(memory, rows_[i], l, w);
}

void Facts::enter(const Memory& memory, int level) {
    (void)memory;  // (the working copies are read by the next harvest: what the game's setup changed there is its own)
    level_ = level;
}

void Facts::leave(Memory& memory, Leave how) {
    if (!valid() || level_ < 0) return;
    const auto l = static_cast<uint16_t>(level_);
    for (uint16_t i = 0; i < rows_.size(); ++i) {
        const Row& r = rows_[i];
        if (!r.live || r.stride == 0 || l >= r.levels) continue;
        for (uint32_t w = 0; w < r.words; ++w) {
            uint32_t& s = shadow_[at(i, l, w)];
            if (how == Leave::kKeep) memory.store(save_address(r, l, w), s);
            else {
                s = memory.load(save_address(r, l, w));
                pending_.erase(at(i, l, w));
            }
        }
    }
    level_ = -1;
}

void Facts::harvest(Memory& memory, std::vector<Fact>& out) {
    if (!valid()) return;
    for (uint16_t i = 0; i < rows_.size(); ++i) {
        const Row& r = rows_[i];
        for (uint16_t l = 0; l < r.levels; ++l)
            for (uint32_t w = 0; w < r.words; ++w) {
                const size_t k = at(i, l, w);
                const uint32_t now = read(memory, r, l, w), was = shadow_[k];
                if (now == was) continue;
                out.push_back({i, l, w, was, now});
                shadow_[k] = now;
                if (r.rule != Rule::kBits && r.rule != Rule::kLast) continue;
                Pending& p = pending_[k];
                const uint32_t changed = r.rule == Rule::kLast ? 0xffffffffu : was ^ now;
                p.mask |= changed;
                p.bits = (p.bits & ~changed) | (now & changed);
                p.remote_mask &= ~changed;  // (this machine's newer change wins over a fact held back)
                p.frames = kPendingFrames + 1;
            }
    }
    for (auto it = pending_.begin(); it != pending_.end();) {
        Pending& p = it->second;
        if (--p.frames > 0) {
            ++it;
            continue;
        }
        const Pending done = p;
        const size_t k = it->first;
        it = pending_.erase(it);
        if (!done.remote_mask) continue;
        // the last fact from elsewhere, on the words this machine held
        uint16_t row = 0;
        while (row + 1u < rows_.size() && offset_[row + 1] <= k) ++row;
        const Row& r = rows_[row];
        const auto level = static_cast<uint16_t>((k - offset_[row]) / r.words);
        const auto word = static_cast<uint32_t>((k - offset_[row]) % r.words);
        const uint32_t was = shadow_[k], value = (was & ~done.remote_mask) | (done.remote_value & done.remote_mask);
        if (value == was) continue;
        write(memory, row, level, word, value);
        if (on_fact_live && (loaded(r, level) || (r.stride == 0 && level_ >= 0))) on_fact_live({row, level, word, was, value});
    }
}

bool Facts::apply(Memory& memory, uint16_t row, uint16_t level, uint32_t word, uint64_t value) {
    if (!valid() || row >= rows_.size() || level >= rows_[row].levels || word >= rows_[row].words) return false;
    const Row& r = rows_[row];
    const size_t k = at(row, level, word);
    const uint32_t was = shadow_[k], low = static_cast<uint32_t>(value);
    uint32_t merged = was;
    switch (r.rule) {
    case Rule::kGrow: merged = was | low; break;
    case Rule::kMax: merged = std::max(was, low); break;
    case Rule::kLast: merged = low; break;
    case Rule::kBits: {
        const auto mask = static_cast<uint32_t>(value >> 32);
        merged = (was & ~mask) | (low & mask);
        break;
    }
    }
    if (auto it = pending_.find(k); it != pending_.end()) {
        // the bits this fact names that this machine changed lately: where it agrees, the change has been heard; where it
        // does not, this machine's value stays until the frames run out (then the fact's)
        Pending& p = it->second;
        const uint32_t named = r.rule == Rule::kBits ? static_cast<uint32_t>(value >> 32) : 0xffffffffu;
        const uint32_t cover = named & p.mask;
        uint32_t differ = cover & (low ^ p.bits);
        if (r.rule == Rule::kLast && differ) differ = 0xffffffffu;  // (a word, not bits)
        p.mask &= ~(cover & ~differ);
        if (differ) {
            p.remote_mask |= differ;
            p.remote_value = (p.remote_value & ~differ) | (low & differ);
            merged = (merged & ~differ) | (was & differ);
        }
        if (!p.mask) pending_.erase(it);
    }
    if (merged == was) return false;
    write(memory, row, level, word, merged);
    if (on_fact_live && (loaded(r, level) || (r.stride == 0 && level_ >= 0))) on_fact_live({row, level, word, was, merged});
    return true;
}

uint32_t Facts::value(uint16_t row, uint16_t level, uint32_t word) const {
    if (row >= rows_.size() || level >= rows_[row].levels || word >= rows_[row].words) return 0;
    return shadow_[at(row, level, word)];
}

bool Facts::split(uint16_t row, uint32_t id, uint16_t& level, uint32_t& word) const {
    if (row >= rows_.size()) return false;
    const Row& r = rows_[row];
    if (id / r.words >= r.levels) return false;
    level = static_cast<uint16_t>(id / r.words);
    word = id % r.words;
    return true;
}

}  // namespace rac::world
