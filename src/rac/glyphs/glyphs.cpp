#include <rac/glyphs/glyphs.h>

#include <algorithm>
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

}  // namespace rac::glyphs
