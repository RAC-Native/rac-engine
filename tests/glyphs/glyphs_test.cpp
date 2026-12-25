// rac::glyphs on its own drawings: the letters fill the cell they are given and nothing outside it, the buttons keep their
// colours and coverage at every density.
#include <rac/glyphs/glyphs.h>

#include <cmath>
#include <cstdio>
#include <vector>

using namespace rac::glyphs;

static int g_failed = 0;
#define CHECK(x) \
    do { \
        if (!(x)) std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x), ++g_failed; \
    } while (0)

int main() {
    const Face face(veldin());
    for (char32_t c = 33; c < 127; ++c) CHECK(face.has(c));
    for (char32_t c : U"ÀÁÂÄÇÈÉÊËÌÍÎÏÑÒÓÔÖÙÚÛÜßàáâäçèéêëìíîïñòóôöùúûü¡¿ªº«»©®°™…")
        if (c != 0) CHECK(face.has(c));
    CHECK(!face.has(0x4e00));
    CHECK(!Face({}).has('A'));

    constexpr uint32_t kUntouched = 0x12345678;
    for (int scale : {1, 2, 3, 5, 8}) {
        const int w = 11 * scale, h = 12 * scale, pad = 3, stride = w + 2 * pad;
        std::vector<uint32_t> px(static_cast<size_t>(stride) * (h + 2 * pad), kUntouched);
        CHECK(face.draw('H', &px[pad * stride + pad], stride, w, h, .76f * scale, .55f * scale));
        uint64_t ink = 0;
        for (int y = 0; y < h + 2 * pad; ++y)
            for (int x = 0; x < stride; ++x) {
                const uint32_t p = px[y * stride + x];
                const bool in = x >= pad && x < pad + w && y >= pad && y < pad + h;
                CHECK(in ? (p & 0xffffff) == 0x808080 && p >> 24 <= 128 : p == kUntouched);
                if (in) ink += p >> 24;
            }
        const double part = static_cast<double>(ink) / 128 / (w * h);
        CHECK(part > .3 && part < .6);  // an H: two stems and a bar
        CHECK(px[(pad + h / 2) * stride + pad + w / 2] >> 24 > 60);     // the bar
        CHECK(px[(pad + h / 5) * stride + pad + w / 2] >> 24 < 30);     // between the stems
        std::vector<uint32_t> none(16, kUntouched);
        CHECK(!face.draw(' ', none.data(), 4, 4, 4, 0, 0) && none[0] == kUntouched);
    }

    for (int i = 0; i < static_cast<int>(Button::kCount); ++i) {
        const Icon icon = button(static_cast<Button>(i));
        CHECK(icon && icon.height == 16);
        double whole = 0;
        for (int k = 0; k < icon.width * 16 * kIconScale * kIconScale; ++k) whole += icon.pixels[k] >> 24;
        whole /= kIconScale * kIconScale;
        for (int scale : {1, 2, 3, 5, 8, 9}) {
            std::vector<uint32_t> px(static_cast<size_t>(icon.width) * 16 * scale * scale);
            draw_icon(icon, px.data(), icon.width * scale, scale);
            double a = 0;
            for (uint32_t p : px) a += p >> 24;
            CHECK(std::abs(a / (scale * scale) - whole) < whole * .02);
            if (scale == kIconScale)
                for (size_t k = 0; k < px.size(); ++k) CHECK(px[k] == (icon.pixels[k] >> 24 != 0 ? icon.pixels[k] : 0));
        }
    }
    CHECK(!button(Button::kCount));
    std::printf(g_failed != 0 ? "%d failed\n" : "glyphs: ok\n", g_failed);
    return g_failed != 0;
}
