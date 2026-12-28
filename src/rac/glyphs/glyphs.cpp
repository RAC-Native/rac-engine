#include <rac/glyphs/glyphs.h>

#include <algorithm>
#include <cmath>
#include <vector>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include <stb_truetype.h>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace rac::glyphs {

void draw_icon(const Icon& icon, uint32_t* dest, int stride, int scale) {
    // The source's and the target's pixels laid on one grid of whole units (so 1080p's 2.4 needs no care: `scale` is whole,
    // but not always a divisor of kIconScale); the colour weighed by the coverage.
    constexpr int d = kIconScale, n = d * d;
    const auto overlap = [scale](int pos, int i) { return static_cast<unsigned>(std::min(pos + d, (i + 1) * scale) - std::max(pos, i * scale)); };
    for (int y = 0; y < icon.height * scale; ++y, dest += stride) {
        const int top = y * d;
        for (int x = 0; x < icon.width * scale; ++x) {
            const int left = x * d;
            uint64_t r = 0, g = 0, b = 0, a = 0;
            for (int j = top / scale; j * scale < top + d; ++j)
                for (int i = left / scale; i * scale < left + d; ++i) {
                    const uint32_t p = icon.pixels[static_cast<size_t>(j) * icon.width * d + i];
                    const uint64_t weight = static_cast<uint64_t>(p >> 24) * overlap(top, j) * overlap(left, i);
                    a += weight;
                    r += (p & 255) * weight;
                    g += (p >> 8 & 255) * weight;
                    b += (p >> 16 & 255) * weight;
                }
            dest[x] = a != 0 ? static_cast<uint32_t>((r / a) | (g / a << 8) | (b / a << 16) | ((a + n / 2) / n << 24)) : 0;
        }
    }
}

struct Face::Info {
    stbtt_fontinfo f{};
    bool ok = false;
};

Face::Face(std::span<const uint8_t> ttf) : info_(std::make_unique<Info>()) {
    info_->ok = !ttf.empty() && stbtt_InitFont(&info_->f, ttf.data(), 0) != 0;
}
Face::~Face() = default;
Face::Face(Face&&) noexcept = default;
Face& Face::operator=(Face&&) noexcept = default;

bool Face::has(char32_t c) const { return info_->ok && stbtt_FindGlyphIndex(&info_->f, static_cast<int>(c)) != 0; }

bool Face::draw(char32_t c, uint32_t* dest, int stride, int w, int h, float inset_x, float inset_y) const {
    if (!has(c) || w <= 0 || h <= 0) return false;
    const stbtt_fontinfo* f = &info_->f;
    const int id = stbtt_FindGlyphIndex(f, static_cast<int>(c));
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    if (stbtt_GetGlyphBox(f, id, &x0, &y0, &x1, &y1) == 0 || x1 <= x0 || y1 <= y0) return false;
    const float dx = std::min(inset_x, static_cast<float>(w) * 0.23f), dy = std::min(inset_y, static_cast<float>(h) * 0.18f);
    const float sx = (static_cast<float>(w) - 2 * dx) / static_cast<float>(x1 - x0), sy = (static_cast<float>(h) - 2 * dy) / static_cast<float>(y1 - y0);
    std::vector<uint8_t> mask(static_cast<size_t>(w) * h, 0);
    // (stb puts the bitmap's corner at the box's floor: the inset's whole pixels are added here)
    const int ix = static_cast<int>(dx), iy = static_cast<int>(dy);
    stbtt_MakeGlyphBitmapSubpixel(f, mask.data() + static_cast<size_t>(iy) * w + ix, w - ix, h - iy, w, sx, sy, dx - static_cast<float>(x0) * sx, dy + static_cast<float>(y1) * sy, id);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) dest[static_cast<ptrdiff_t>(y) * stride + x] = 0x00808080u | (static_cast<uint32_t>(mask[static_cast<size_t>(y) * w + x] + 1) / 2 << 24);
    return true;
}

float Face::length(std::u32string_view text, float size) const {
    if (!info_->ok) return 0;
    const stbtt_fontinfo* f = &info_->f;
    const float k = stbtt_ScaleForPixelHeight(f, size);
    float x = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        int advance = 0, side = 0;
        stbtt_GetCodepointHMetrics(f, static_cast<int>(text[i]), &advance, &side);
        x += k * static_cast<float>(advance + (i + 1 < text.size() ? stbtt_GetCodepointKernAdvance(f, static_cast<int>(text[i]), static_cast<int>(text[i + 1])) : 0));
    }
    return x;
}

void Face::write(std::u32string_view text, uint32_t* dest, int w, int h, float x, float y, float size, uint32_t colour) const {
    if (!info_->ok) return;
    const stbtt_fontinfo* f = &info_->f;
    const float k = stbtt_ScaleForPixelHeight(f, size);
    std::vector<uint8_t> mask;
    for (size_t i = 0; i < text.size(); x += length(text.substr(i, 2), size) - (i + 1 < text.size() ? length(text.substr(i + 1, 1), size) : 0), ++i) {
        const float left = std::floor(x), top = std::floor(y);
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        stbtt_GetCodepointBitmapBoxSubpixel(f, static_cast<int>(text[i]), k, k, x - left, y - top, &x0, &y0, &x1, &y1);
        const int mw = x1 - x0, mh = y1 - y0;
        if (mw <= 0 || mh <= 0) continue;
        mask.assign(static_cast<size_t>(mw) * mh, 0);
        stbtt_MakeCodepointBitmapSubpixel(f, mask.data(), mw, mh, mw, k, k, x - left, y - top, static_cast<int>(text[i]));
        for (int j = 0; j < mh; ++j)
            for (int c = 0; c < mw; ++c) {
                const int px = static_cast<int>(left) + x0 + c, py = static_cast<int>(top) + y0 + j;
                if (px < 0 || py < 0 || px >= w || py >= h) continue;
                uint32_t& d = dest[static_cast<ptrdiff_t>(py) * w + px];
                const uint32_t a = mask[static_cast<size_t>(j) * mw + c];
                uint32_t out = 0xff000000u;
                for (int s = 0; s < 24; s += 8) out |= ((colour >> s & 255) * a + (d >> s & 255) * (255 - a) + 127) / 255 << s;
                d = out;
            }
    }
}

}  // namespace rac::glyphs
