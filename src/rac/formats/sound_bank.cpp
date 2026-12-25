// The samples of a 989snd bank (sound_bank.h). The layout is the engine's player's (rac/sound/989snd/game/sound/989snd/loader.cpp, after
// OpenGOAL's), read here with every place checked.
#include <rac/formats/sound_bank.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <tuple>

namespace rac::formats {

namespace {

using Bytes = std::span<const std::uint8_t>;
constexpr std::size_t kBlock = 16;

bool has(Bytes b, std::size_t at, std::size_t n) { return at <= b.size() && n <= b.size() - at; }
std::uint32_t u32(Bytes b, std::size_t at) {
    std::uint32_t v = 0;
    if (has(b, at, 4)) std::memcpy(&v, b.data() + at, 4);
    return v;
}
std::uint16_t u16(Bytes b, std::size_t at) {
    std::uint16_t v = 0;
    if (has(b, at, 2)) std::memcpy(&v, b.data() + at, 2);
    return v;
}

struct Part {
    std::size_t offset = 0, size = 0;
};
// The two parts, when they are a bank's
bool parts(Bytes b, Part& block, Part& samples) {
    const std::uint32_t kind = u32(b, 0), n = u32(b, 4);
    if (!has(b, 0, 0x18) || (kind != 1 && kind != 3) || n < 2 || n > 3) return false;
    block = {u32(b, 8), u32(b, 12)};
    samples = {u32(b, 16), u32(b, 20)};
    return block.offset >= 8 + 8 * std::size_t{n} && block.size >= 0x38 && has(b, block.offset, 0x38) && std::memcmp(b.data() + block.offset, "SBlk", 4) == 0;
}

std::uint32_t rate_of(int note, int fine) {
    const double base = note >= 0 ? 44100.0 : 48000.0;
    const double hz = base * std::exp2((60 - std::abs(note) + fine / 128.0) / 12.0);
    return static_cast<std::uint32_t>(std::lround(std::clamp(hz, 1.0, 192000.0)));  // (the SPU2 goes no faster)
}

void put_big(std::vector<std::uint8_t>& b, std::size_t at, std::uint32_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> (8 * (bytes - 1 - i)));
}
std::uint32_t big(Bytes b, std::size_t at, int bytes) {
    std::uint32_t v = 0;
    for (int i = 0; i < bytes; ++i) v = v << 8 | b[at + static_cast<std::size_t>(i)];
    return v;
}

}  // namespace

std::size_t sound_bank_size(Bytes data) {
    Part block, samples;
    if (!parts(data, block, samples)) return 0;
    std::size_t end = std::max(block.offset + block.size, samples.offset + samples.size);
    if (u32(data, 4) == 3) end = std::max(end, std::size_t{u32(data, 24)} + u32(data, 28));
    return end;
}

bool read_sound_bank(Bytes data, SoundBank& out, std::string& error) {
    out = SoundBank{};
    const auto fail = [&](const char* why) {
        out = SoundBank{};
        error = why;
        return false;
    };
    Part at, where;
    if (!parts(data, at, where)) return fail("not a sound bank");
    if (!has(data, at.offset, at.size) || !has(data, where.offset, where.size)) return fail("a sound bank cut short");
    const Bytes b = data.subspan(at.offset, at.size), wave = data.subspan(where.offset, where.size);
    out.version = u32(b, 4);
    if (out.version != 1 && out.version != 2) return fail("a sound bank of another version");
    const bool second = out.version == 2;
    out.sounds = u16(b, 0x16);
    const std::size_t sounds = u32(b, 0x1c), steps = u32(b, 0x20), more = second ? u32(b, 0x34) : 0, step = second ? 8 : 0x28;
    if (!has(b, sounds, std::size_t{12} * out.sounds)) return fail("a sound bank whose sounds are past its end");

    // where the sample that has each block ends (0: it never does)
    std::vector<std::uint32_t> ends(wave.size() / kBlock);
    for (std::size_t i = ends.size(); i-- > 0;)
        ends[i] = (wave[i * kBlock + 1] & 1) != 0 ? static_cast<std::uint32_t>((i + 1) * kBlock) : i + 1 < ends.size() ? ends[i + 1] : 0;

    // a tone by its sample, note and envelope: the sounds that play it
    std::map<std::tuple<std::uint32_t, std::int8_t, std::int8_t, std::uint16_t, std::uint16_t>, std::vector<std::uint16_t>> tones;
    for (std::uint32_t s = 0; s < out.sounds; ++s) {
        const std::size_t row = sounds + std::size_t{12} * s;
        const int count = static_cast<std::int8_t>(b[row + 4]);
        const std::size_t first = steps + u32(b, row + 8);
        for (int i = 0; i < count; ++i) {
            const std::size_t g = first + step * static_cast<std::size_t>(i);
            if (!has(b, g, step)) {
                ++out.lost;
                break;
            }
            const std::uint32_t op = u32(b, g), type = second ? op >> 24 : op;
            if (type != 1 && type != 9) continue;  // (a tone, and the other kind of one)
            const std::size_t tone = second ? more + (op & 0xffffff) : g + 8;
            const std::uint32_t from = u32(b, tone + 0x10);
            if (!has(b, tone, 0x18) || from % kBlock != 0 || from / kBlock >= ends.size() || ends[from / kBlock] == 0) {
                ++out.lost;
                continue;
            }
            auto& by = tones[{from, static_cast<std::int8_t>(b[tone + 2]), static_cast<std::int8_t>(b[tone + 3]), u16(b, tone + 10), u16(b, tone + 12)}];
            if (by.empty() || by.back() != s) by.push_back(static_cast<std::uint16_t>(s));
        }
    }
    for (auto& [tone, by] : tones) {
        SoundSample t;
        std::tie(t.offset, t.note, t.fine, t.adsr1, t.adsr2) = tone;
        t.rate = rate_of(t.note, t.fine);
        t.size = ends[t.offset / kBlock] - t.offset;
        t.sounds = std::move(by);
        out.samples.push_back(std::move(t));
    }
    out.blocks.assign(wave.begin(), wave.end());
    return true;
}

Vag take(const SoundBank& bank, const SoundSample& s) {
    const auto from = bank.blocks.begin() + static_cast<std::ptrdiff_t>(s.offset);
    return {s.rate, s.adsr1, s.adsr2, {from, from + static_cast<std::ptrdiff_t>(s.size)}};
}

std::vector<std::uint8_t> vag_bytes(const Vag& s) {
    std::vector<std::uint8_t> b(0x30);
    std::memcpy(b.data(), "VAGp", 4);
    put_big(b, 0x04, 0x20, 4);
    put_big(b, 0x0c, static_cast<std::uint32_t>(s.adpcm.size()), 4);
    put_big(b, 0x10, s.rate, 4);
    put_big(b, 0x1a, s.adsr1, 2);
    put_big(b, 0x1c, s.adsr2, 2);
    b.insert(b.end(), s.adpcm.begin(), s.adpcm.end());
    return b;
}

bool read_vag(Bytes file, Vag& out) {
    if (!has(file, 0, 0x30) || std::memcmp(file.data(), "VAGp", 4) != 0) return false;
    const std::size_t size = big(file, 0x0c, 4);
    if (size == 0 || size % kBlock != 0 || size != file.size() - 0x30) return false;
    out = Vag{};
    out.rate = big(file, 0x10, 4);
    out.adsr1 = static_cast<std::uint16_t>(big(file, 0x1a, 2));
    out.adsr2 = static_cast<std::uint16_t>(big(file, 0x1c, 2));
    out.adpcm.assign(file.begin() + 0x30, file.end());
    return out.rate != 0 && out.rate <= 192000;
}

std::vector<std::int16_t> decode_adpcm(Bytes blocks, std::ptrdiff_t* loop) {
    constexpr int kFilters[5][2] = {{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}};
    std::vector<std::int16_t> out;
    out.reserve(blocks.size() / kBlock * 28);
    std::ptrdiff_t start = 0;
    bool repeats = false;
    int one = 0, two = 0;  // (the last samples)
    for (std::size_t at = 0; at + kBlock <= blocks.size(); at += kBlock) {
        const std::uint8_t *b = blocks.data() + at, flags = b[1];
        if ((flags & 4) != 0) start = static_cast<std::ptrdiff_t>(out.size());
        const int shift = (b[0] & 15) > 12 ? 9 : b[0] & 15, *filter = kFilters[std::min(b[0] >> 4 & 7, 4)];
        for (int i = 0; i < 28; ++i) {
            const int nibble = b[2 + i / 2] >> (i % 2 * 4) & 15;
            int v = static_cast<std::int16_t>(nibble << 12) >> shift;
            v += filter[0] * one >> 6;
            v += filter[1] * two >> 6;
            two = one;
            one = std::clamp(v, -32768, 32767);
            out.push_back(static_cast<std::int16_t>(one));
        }
        if ((flags & 1) != 0) {
            repeats = (flags & 2) != 0;
            break;
        }
    }
    if (loop != nullptr) *loop = repeats ? start : -1;
    return out;
}

}  // namespace rac::formats
