#include <rac/ui/cursor.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace rac::ui {
namespace {
struct P {
    float x, y;
};
// The arrow, in a unit square: its tip, down the left side, the notch, the tail, the right corner. (Shorter and wider than a
// desktop's: the games' buttons are heavy shapes.)
constexpr std::array<P, 7> kArrow{{{0.10f, 0.07f}, {0.10f, 0.80f}, {0.295f, 0.635f}, {0.42f, 0.91f}, {0.60f, 0.83f}, {0.475f, 0.565f}, {0.74f, 0.56f}}};

// The distance to the arrow's side, negative inside.
float arrow_distance(float x, float y) {
    float best = 1e9f;
    bool in = false;
    for (size_t i = 0, j = kArrow.size() - 1; i < kArrow.size(); j = i++) {
        const P a = kArrow[i], b = kArrow[j];
        const float ex = b.x - a.x, ey = b.y - a.y, px = x - a.x, py = y - a.y;
        const float t = std::clamp((px * ex + py * ey) / (ex * ex + ey * ey), 0.0f, 1.0f);
        best = std::min(best, std::hypot(px - ex * t, py - ey * t));
        if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in ? -best : best;
}
}  // namespace

CursorImage cursor_image(int size, const CursorStyle& style) {
    CursorImage img;
    img.size = std::clamp(size, 8, 256);
    const float n = static_cast<float>(img.size);
    img.hot_x = static_cast<int>(std::lround(kArrow[0].x * n));
    img.hot_y = static_cast<int>(std::lround(kArrow[0].y * n));
    img.rgba.resize(static_cast<size_t>(img.size) * static_cast<size_t>(img.size) * 4);
    const float outline = std::max(0.045f, 1.2f / n), rim = std::max(0.045f, 1.0f / n);
    constexpr int kSub = 4;  // (samples a side)
    for (int py = 0; py < img.size; ++py) {
        for (int px = 0; px < img.size; ++px) {
            float r = 0.0f, g = 0.0f, b = 0.0f, hits = 0.0f;
            for (int s = 0; s < kSub * kSub; ++s) {
                const float x = (static_cast<float>(px) + (static_cast<float>(s % kSub) + 0.5f) / kSub) / n;
                const float y = (static_cast<float>(py) + (static_cast<float>(s / kSub) + 0.5f) / kSub) / n;
                const float d = arrow_distance(x, y);
                if (d > outline) continue;
                Rgb c = style.outline;
                float k = 0.0f;
                if (d < -rim) k = std::clamp((y - 0.07f) / 0.84f, 0.0f, 1.0f);
                if (d < 0.0f) c = d < -rim ? style.top : style.edge;
                const auto mix = [k](uint8_t a, uint8_t z) { return static_cast<float>(a) + (static_cast<float>(z) - static_cast<float>(a)) * k; };
                const Rgb z = d < -rim ? style.bottom : c;
                r += mix(c.r, z.r);
                g += mix(c.g, z.g);
                b += mix(c.b, z.b);
                hits += 1.0f;
            }
            uint8_t* out = &img.rgba[(static_cast<size_t>(py) * static_cast<size_t>(img.size) + static_cast<size_t>(px)) * 4];
            if (hits <= 0.0f) continue;
            out[0] = static_cast<uint8_t>(std::lround(r / hits));
            out[1] = static_cast<uint8_t>(std::lround(g / hits));
            out[2] = static_cast<uint8_t>(std::lround(b / hits));
            out[3] = static_cast<uint8_t>(std::lround(255.0f * hits / (kSub * kSub)));
        }
    }
    return img;
}

int cursor_size(int height) { return std::clamp((height / 16 + 4) / 8 * 8, 32, 64); }

}  // namespace rac::ui
