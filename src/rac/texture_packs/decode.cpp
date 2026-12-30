#include "packs.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <lodepng.h>
#define BCDECDEF static inline
#define BCDEC_IMPLEMENTATION
#include <bcdec.h>

namespace rac::packs {
namespace {
using u32 = std::uint32_t;
using View = std::span<const std::uint8_t>;

bool fits(u32 w, u32 h) { return w && h && w <= 8192 && h <= 8192 && std::uint64_t(w) * h <= 4096 * 4096; }

bool dds(View data, Image& image) {
    if (data.size() < 128) return false;
    auto word = [&](size_t at) {
        u32 value;
        std::memcpy(&value, data.data() + at, 4);
        return value;
    };
    if (word(4) != 124 || word(76) != 32 || (word(112) & 0x20fe00)) return false;
    u32 w = image.w = word(16), h = image.h = word(12);
    if (!fits(w, h)) return false;
    const unsigned count = std::max(1u, word(28));
    if (count > unsigned(std::bit_width(std::max(w, h)))) return false;
    size_t pos = 128;
    unsigned block = 0, stride = 0;
    bool reverse = false, alpha = false;
    void (*read)(const void*, void*, int) = nullptr;
    if (word(80) & 4) {
        u32 format = word(84);
        if (format == 0x30315844) { // DX10, one 2D image
            if (data.size() < 148 || word(132) != 3 || word(140) != 1 || (word(136) & 4)) return false;
            pos = 148;
            format = word(128);
        } else {
            if ((format & 0xffffff) != 0x545844) return false;
            const unsigned v = format >> 24;
            if (v < '1' || v > '5') return false;
            format = v == '1' ? 71 : v <= '3' ? 74 : 77;
        }
        block = format == 71 ? 8 : 16;
        switch (format) {
        case 71:
            read = bcdec_bc1;
            break;
        case 74:
            read = bcdec_bc2;
            break;
        case 77:
            read = bcdec_bc3;
            break;
        case 98:
            read = bcdec_bc7;
            break;
        default:
            return false;
        }
    } else {
        if (!(word(80) & 64) || (word(88) != 24 && word(88) != 32) || word(96) != 0xff00) return false;
        reverse = word(92) == 0xff0000;
        if (word(92) != (reverse ? 0xff0000u : 255u) || word(100) != (reverse ? 255u : 0xff0000u)) return false;
        stride = word(88) / 8;
        alpha = stride == 4 && word(104) == 0xff000000;
    }
    for (unsigned l = 0; l < count; ++l) {
        auto& pixels = image.mips.emplace_back(size_t(w) * h);
        if (read) {
            for (unsigned y = 0; y < h; y += 4)
                for (unsigned x = 0; x < w; x += 4) {
                    if (block > data.size() - pos) return false;
                    alignas(8) std::uint8_t src[16]{};
                    std::memcpy(src, data.data() + pos, block);
                    pos += block;
                    u32 tile[16];
                    read(src, tile, 16);
                    for (unsigned j = 0; j < std::min(h - y, 4u); ++j)
                        std::copy_n(tile + j * 4, std::min(w - x, 4u), pixels.data() + (y + j) * w + x);
                }
        } else {
            const size_t pitch = l == 0 && (word(8) & 8) ? word(20) : stride * w;
            if (pitch < stride * w || pitch > (data.size() - pos) / h) return false;
            for (unsigned y = 0; y < h; ++y, pos += pitch)
                for (unsigned x = 0; x < w; ++x) {
                    auto p = data.data() + pos + x * stride;
                    pixels[y * w + x] = p[reverse ? 2 : 0] | u32(p[1]) << 8 | u32(p[reverse ? 0 : 2]) << 16 | (alpha ? u32(p[3]) : 128u) << 24;
                }
        }
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
    }
    return true;
}

u32 average(u32 a, u32 b, u32 c, u32 d) {
    auto part = [](u32 x) { return x & 0x00ff00ff; };
    auto mean = [&](int n) { return part((part(a >> n) + part(b >> n) + part(c >> n) + part(d >> n) + 0x20002) >> 2); };
    return mean(0) | mean(8) << 8;
}
} // namespace

bool decode(View data, Image& out) {
    if (data.size() < 33) return false;
    Image image;
    if (std::memcmp(data.data(), "DDS ", 4) == 0) {
        if (!dds(data, image)) return false;
    } else {
        lodepng::State state;
        auto& w = image.w;
        auto& h = image.h;
        if (lodepng_inspect(&w, &h, &state, data.data(), data.size()) || !fits(w, h)) return false;
        Bytes rgba;
        state.decoder.zlibsettings.max_output_size = 128u << 20;
        if (lodepng::decode(rgba, w, h, state, data.data(), data.size()) || rgba.size() != w * h * 4) return false;
        auto& pixels = image.mips.emplace_back(w * h);
        std::memcpy(pixels.data(), rgba.data(), rgba.size());
        if (!lodepng_can_have_alpha(&state.info_png.color))
            for (auto& pixel : pixels) pixel = (pixel & 0xffffff) | 0x80000000u;
    }
    // Preserve supplied mips and generate the rest.
    for (unsigned l = 1; image.w >> (l - 1) > 1 || image.h >> (l - 1) > 1; ++l) {
        if (l < image.mips.size()) continue;
        unsigned w = std::max(1u, image.w >> l), h = std::max(1u, image.h >> l);
        unsigned row = std::max(1u, image.w >> (l - 1));
        auto& mip = image.mips.emplace_back(w * h);
        auto& prev = image.mips[l - 1];
        for (unsigned y = 0; y < h; ++y) {
            auto a = prev.data() + y * 2 * row, b = a + (image.h >> (l - 1) > 1 ? row : 0);
            for (unsigned x = 0; x < w; ++x) {
                unsigned i = x * 2, j = i + (row > 1);
                mip[y * w + x] = average(a[i], a[j], b[i], b[j]);
            }
        }
    }
    for (auto& mip : image.mips)
        for (u32 p : mip)
            if ((p >> 24) < 128) image.opaque = false;
    out = std::move(image);
    return true;
}

void copy(const Image& image, unsigned mip, unsigned w, unsigned h, u32* dest, bool native) {
    const auto last = unsigned(image.mips.size() - 1);
    mip = std::min(mip, last);
    while (mip < last && image.w >> (mip + 1) >= w && image.h >> (mip + 1) >= h) ++mip;
    const unsigned sw = std::max(1u, image.w >> mip), sh = std::max(1u, image.h >> mip);
    const auto& src = image.mips[mip];
    for (unsigned y = 0; y < h; ++y)
        for (unsigned x = 0; x < w; ++x) {
            const u32 p = src[(y * sh / h) * sw + x * sw / w];
            *dest++ = native ? (p & 0xffffff) | std::min(255u, (p >> 24) * 2) << 24 : p;
        }
}
} // namespace rac::packs
