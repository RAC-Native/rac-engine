#include <rac/level/colour_table.h>

#include <algorithm>
#include <cstring>

namespace rac::level {

std::uint32_t ColourTable::add(std::uint32_t count) {
    runs_.push_back({static_cast<std::uint32_t>(table_.size()), count});
    table_.resize(table_.size() + count);
    return static_cast<std::uint32_t>(runs_.size() - 1);
}
void ColourTable::change(std::uint32_t run) {
    if (!runs_[run].changed) changed_.push_back(run);
    runs_[run].changed = true;
}

std::uint32_t ColourTable::add_tie(const formats::TieClass& c) {
    const std::uint32_t run = add(static_cast<std::uint32_t>(c.mixes.size()));
    ties_.push_back({&c, run});
    return runs_[run].first;
}
bool ColourTable::light(std::uint32_t tie, std::span<const std::uint32_t> own, const std::uint32_t* special) {
    if (tie >= ties_.size() || own.size() != ties_[tie].of->colours) return false;
    Tie& t = ties_[tie];
    std::uint32_t* to = table_.data() + runs_[t.run].first;
    bool other = t.lit != 7;
    for (const formats::TieMix& m : t.of->mixes) {
        const std::uint32_t c = formats::mixed(m, own, special);
        other |= *to != c;
        *to++ = c;
    }
    t.lit = 7;
    if (other) change(t.run);
    return true;
}
bool ColourTable::light_detail(std::uint32_t tie, std::uint32_t detail, std::span<const std::uint32_t> words) {
    if (tie >= ties_.size() || detail > 2 || words.size() != ties_[tie].of->colour_of[detail].size()) return false;
    Tie& t = ties_[tie];
    std::uint32_t* to = table_.data() + runs_[t.run].first;
    bool other = (t.lit >> detail & 1) == 0;
    for (std::size_t i = 0; i < words.size(); ++i) {
        std::uint32_t& c = to[t.of->colour_of[detail][i]];
        other |= c != words[i];
        c = words[i];
    }
    t.lit = static_cast<std::uint8_t>(t.lit | 1u << detail);
    if (other) change(t.run);
    return true;
}

bool ColourTable::copy(const Copy& c, std::span<const std::uint8_t> memory) {
    const Run& r = runs_[c.run];
    if (c.at > memory.size() || std::size_t{r.count} * 4 > memory.size() - c.at) return false;
    const std::uint8_t* from = memory.data() + c.at;
    std::uint32_t* to = table_.data() + r.first;
    if (!c.solid) {
        if (std::memcmp(to, from, std::size_t{r.count} * 4) == 0) return false;
        std::memcpy(to, from, std::size_t{r.count} * 4);
        return true;
    }
    std::uint32_t other = 0;
    for (std::uint32_t i = 0; i < r.count; ++i) {
        std::uint32_t v;
        std::memcpy(&v, from + std::size_t{i} * 4, 4);
        v = (v & 0xffffff) | 0x80000000u;
        other |= to[i] ^ v;
        to[i] = v;
    }
    return other != 0;
}
std::uint32_t ColourTable::watch(std::span<const std::uint8_t> memory, std::uint32_t at, std::uint32_t count, bool solid) {
    copies_.push_back({at, add(count), solid});
    copy(copies_.back(), memory);
    return runs_[copies_.back().run].first;
}
void ColourTable::update(std::span<const std::uint8_t> memory) {
    for (const Copy& c : copies_)
        if (copy(c, memory)) change(c.run);
}

ColourTable::Changes ColourTable::take() {
    Changes out;
    std::sort(changed_.begin(), changed_.end());  // (neighbours in the table go as one)
    std::size_t total = 0, at = 0;
    for (const std::uint32_t r : changed_) total += runs_[r].count;
    out.rgba.resize(total);
    for (const std::uint32_t i : changed_) {
        Run& r = runs_[i];
        r.changed = false;
        if (r.count == 0) continue;
        std::copy_n(table_.data() + r.first, r.count, out.rgba.data() + at);
        if (!out.relit.empty() && out.relit.back().first + out.relit.back().rgba.size() == r.first)
            out.relit.back().rgba = {out.relit.back().rgba.data(), out.relit.back().rgba.size() + r.count};
        else out.relit.push_back({r.first, {out.rgba.data() + at, r.count}});
        at += r.count;
    }
    changed_.clear();
    return out;
}

}  // namespace rac::level
