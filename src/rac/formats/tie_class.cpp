// See tie_class.h.
#include <rac/formats/tie_class.h>

#include <rac/formats/packet_bytes.h>

#include <algorithm>
#include <map>

namespace rac::formats {

namespace {

using Bytes = PacketBytes;
std::size_t padded(std::size_t n) { return (n + 3) & ~std::size_t{3}; }

// `d`: the packet's data; `e`: its entry in its detail's table
const char* read_packet(Bytes& in, std::size_t d, std::size_t e, TiePacket& out) {
    const std::size_t first = d + in.at<std::uint8_t>(e + 8) * std::size_t{16}, end = first + in.at<std::uint8_t>(e + 9) * std::size_t{16};
    // singles and duals are two quadwords (x y z slot, s t q second slot), the morphing ones three (what the next shape adds and the
    // slot, the position, s t q second slot). Each list goes up to the vertex whose slot is its marker, and the ones the program's loop
    // has under way by then
    constexpr std::size_t kSize[4] = {16, 16, 24, 24};
    constexpr std::uint32_t kUnderWay[4] = {3, 2, 0, 0};
    std::map<std::int32_t, std::uint16_t> by_slot;  // (written by several: the last one's, as the program writes them)
    std::size_t v = first;
    for (std::size_t l = 0; l < 4; ++l) {
        const std::int16_t marker = in.at<std::uint8_t>(d + 0x24 + l);
        if (l > 0 && marker == 0) continue;
        std::uint32_t count = 1;
        for (std::size_t a = v;; a += kSize[l], ++count) {
            if (a + kSize[l] > end) return "a packet's vertices do not end";
            if (in.at<std::int16_t>(a + 6) == marker) break;
        }
        count += kUnderWay[l];
        for (; count != 0; --count, v += kSize[l]) {
            TieVertex x;
            x.pos = in.three<std::int16_t>(v + (l >= 2 ? 8 : 0));
            if (l >= 2) x.morph = in.three<std::int16_t>(v);
            x.stq = in.three<std::int16_t>(v + kSize[l] - 8);
            const std::int16_t slot = in.at<std::int16_t>(v + 6), second = in.at<std::int16_t>(v + kSize[l] - 2);
            const auto index = static_cast<std::uint16_t>(out.vertices.size());
            by_slot[slot] = index;
            if (second != 0) by_slot[second] = index;
            out.vertices.push_back(x);
        }
    }
    // the first texture's registers are at the packet's start, then one's at each destination (+0x00) from the next source (+0x10)
    std::int32_t to[4], from[4];
    for (std::size_t k = 0; k < 4; ++k) to[k] = in.at<std::int32_t>(d + 4 * k), from[k] = in.at<std::int32_t>(d + 0x10 + 4 * k);
    const std::uint32_t strips = in.at<std::uint8_t>(d + 0x23);
    for (std::uint32_t k = 0; k < strips; ++k) {
        const std::size_t r = d + 0x2c + 4 * std::size_t{k};
        const std::uint32_t count = in.at<std::uint8_t>(r);
        const std::int32_t tag = in.at<std::uint8_t>(r + 2);
        std::size_t texture = 0;
        for (std::size_t j = 0; j < 3; ++j)
            if (to[j] > 0 && to[j] < tag) texture = j + 1;
        if (from[texture] < 0 || from[texture] >= 0x50 * 16) return "a strip's texture is not the class's";
        TieStrip s;
        s.texture = static_cast<std::uint8_t>(from[texture] / 0x50);
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto at = by_slot.find(tag + 1 + 3 * static_cast<std::int32_t>(i));
            if (at == by_slot.end()) return "a strip goes through a vertex that is not there";
            s.vertices.push_back(at->second);
        }
        out.strips.push_back(std::move(s));
    }
    return in.good ? nullptr : "a packet past the data";
}

// A detail's recipes are at the class's +0x34 plus its halfword at +0x2a: 32 bytes of block sizes in quadwords (0 ends them), then
// the blocks. A block starts with halfwords: the bytes of its six lists (copies, (a+b)/2, (a+3b)/4, (2a+b+c)/4, (a+b+c+d)/4, zeros)
// and the quadwords it writes; then the lists, their places in bytes of 4-byte colours
const char* read_colours(Bytes& in, std::size_t at, std::size_t base, TieClass& out) {
    out.colours = in.at<std::uint16_t>(at + 0x38);
    if (out.colours > kTieSpecialColour + 1u) return "too many colours";
    std::map<TieMix, std::uint32_t> index;
    for (std::size_t d = 0; d < 3; ++d) {
        std::size_t want = 0;
        for (const TiePacket& p : out.details[d]) want += padded(p.vertices.size());
        if (want == 0) continue;
        std::vector<std::uint32_t>& words = out.colour_of[d];
        constexpr std::uint32_t kUnset = ~0u;
        const std::size_t table = base + in.at<std::uint32_t>(at + 0x34) + in.at<std::uint16_t>(at + 0x2a + 2 * d);
        std::size_t block = table + 32;
        for (std::size_t s = 0; s < 32; ++s) {
            const std::uint32_t size = in.at<std::uint8_t>(table + s);
            if (size == 0) break;
            std::array<std::size_t, 7> h;
            for (std::size_t i = 0; i < h.size(); ++i) h[i] = in.at<std::uint16_t>(block + 2 * i);
            std::size_t q = block + 16;
            block += std::size_t{size} * 16;
            const std::size_t from = words.size();
            words.resize(from + h[6] * 4, kUnset);
            bool good = true;
            const auto put = [&](std::array<std::uint32_t, 4> of, std::size_t word) {
                TieMix m;
                for (std::size_t i = 0; i < 4; ++i) {
                    good = good && (of[i] < out.colours || of[i] == kTieSpecialColour || of[i] == kTieNoColour);
                    m.of[i] = static_cast<std::uint16_t>(of[i]);
                }
                std::sort(m.of.begin(), m.of.end());
                const auto [it, fresh] = index.insert({m, static_cast<std::uint32_t>(out.mixes.size())});
                if (fresh) out.mixes.push_back(m);
                if (from + word < words.size()) words[from + word] = it->second;
                else good = false;
            };
            const auto half = [&](std::size_t a) { return in.at<std::uint16_t>(a) / 4u; };
            for (std::size_t end = q + h[0]; q < end; q += 4) {
                const std::uint32_t a = half(q);
                put({a, a, a, a}, half(q + 2));
            }
            for (std::size_t end = q + h[1]; q < end; q += 4) {
                const std::uint32_t w = in.at<std::uint32_t>(q), a = w >> 23, b = w >> 14 & 511;
                put({a, a, b, b}, (w & 0x3ffc) / 4);
            }
            for (std::size_t end = q + h[2]; q < end; q += 4) {
                const std::uint32_t w = in.at<std::uint32_t>(q), a = w >> 14 & 511, b = w >> 23;
                put({a, a, a, b}, (w & 0x3ffc) / 4);
            }
            for (std::size_t end = q + h[3]; q < end; q += 8) put({half(q), half(q), half(q + 2), half(q + 4)}, half(q + 6));
            for (std::size_t end = q + h[4]; q < end; q += 8) {
                const std::uint32_t w = in.at<std::uint32_t>(q);
                put({w >> 2 & 511, w >> 11 & 511, w >> 20 & 511, half(q + 4)}, half(q + 6));
            }
            for (std::size_t end = q + h[5]; q < end; q += 2) put({kTieNoColour, kTieNoColour, kTieNoColour, kTieNoColour}, half(q));
            if (!good || q > block) return "its colours' recipes are not as expected";
        }
        if (words.size() != want || std::find(words.begin(), words.end(), kUnset) != words.end()) return "its colours are not its vertices'";
    }
    return in.good ? nullptr : "its colours are past the data";
}

}  // namespace

TextureUse texture_use(std::span<const std::uint8_t> data, std::size_t at, std::size_t count) {
    Bytes in{data};
    TextureUse u;
    for (std::size_t k = 0; k < count; ++k, at += 16) {
        const std::uint32_t value = in.at<std::uint32_t>(at), reg = in.at<std::uint8_t>(at + 8);
        if (reg == 0x08 || reg == 0x09) u.clamp = static_cast<std::uint8_t>(((value & 3) == 1 ? 1 : 0) | ((value >> 2 & 3) == 1 ? 2 : 0));
        if (reg == 0x14 || reg == 0x15) u.levels = static_cast<std::uint8_t>((value >> 2 & 7) + 1);
    }
    return u;
}

bool read_tie_class(std::span<const std::uint8_t> data, std::size_t at, std::size_t base, TieClass& out, std::string& error) {
    Bytes in{data};
    out = {};
    const char* why = nullptr;
    for (std::size_t k = 0; k < 3; ++k) out.distances[k] = in.at<float>(at + 0x10 + 4 * k);
    out.scale = in.at<float>(at + 0x40);
    for (std::size_t k = 0; k < 4; ++k) out.bounds[k] = in.at<float>(at + 0x50 + 4 * k);
    if (!in.good) why = "past the data";
    for (std::size_t k = 0, n = in.at<std::uint8_t>(at + 0x0f); k < n; ++k) out.textures.push_back(texture_use(data, base + in.at<std::uint32_t>(at + 0x1c) + 0x50 * k, 5));
    for (std::size_t d = 0; d < 3 && why == nullptr; ++d) {
        const std::size_t table = base + in.at<std::uint32_t>(at + 4 * d), count = in.at<std::uint8_t>(at + 0x0c + d);
        for (std::size_t k = 0; k < count && why == nullptr; ++k) {
            // (a packet's place counts from its table; RAC3's load makes it an address)
            const std::size_t place = in.at<std::uint32_t>(table + 16 * k);
            why = read_packet(in, base == 0 && place >= table ? place : table + place, table + 16 * k, out.details[d].emplace_back());
        }
    }
    if (why == nullptr) why = read_colours(in, at, base, out);
    if (why == nullptr) return true;
    out = {}, error = why;
    return false;
}

std::uint32_t mixed(const TieMix& m, std::span<const std::uint32_t> own, const std::uint32_t* special) {
    std::uint32_t even = 0, odd = 0;  // (two channels each, sixteen bits apart)
    for (const std::uint16_t i : m.of) {
        const std::uint32_t c = i == kTieSpecialColour && special != nullptr ? *special : i < own.size() ? own[i] : 0;
        even += c & 0x00ff00ff;
        odd += c >> 8 & 0x00ff00ff;
    }
    return (even >> 2 & 0x00ff00ff) | (odd >> 2 & 0x00ff00ff) << 8;
}

}  // namespace rac::formats
