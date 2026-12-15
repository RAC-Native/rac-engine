// tests/level/sea.cpp: rac/level/gc_sea.h without a game: wherever a view sees the water's plane there is sea, its points are where the
// waves say and what it mirrors is no farther than one picture. Exit 0: pass
#include <rac/level/gc_sea.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace rac;
using namespace rac::scene;

namespace {
int g_bad = 0;
void check(bool ok, const char* what) {
    std::printf("%s: %s\n", ok ? "ok" : "BAD", what);
    g_bad += !ok;
}
View looking(float yaw, float pitch, float roll, float tan_y, float wide, float over) {
    View v;
    v.eye = {100, -50, 10 + over};
    const float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch), cr = std::cos(roll), sr = std::sin(roll);
    v.forward = {cy * cp, sy * cp, sp};
    const Vec3 r{sy, -cy, 0}, u{-cy * sp, -sy * sp, cp};
    v.right = {r.x * cr + u.x * sr, r.y * cr + u.y * sr, r.z * cr + u.z * sr};
    v.up = {u.x * cr - r.x * sr, u.y * cr - r.y * sr, u.z * cr - r.z * sr};
    v.tan_y = tan_y, v.tan_x = tan_y * wide;
    return v;
}
// is the point of the flat water under one of the triangles?
bool covered(const std::vector<SurfaceVertex>& t, float x, float y) {
    for (std::size_t i = 0; i + 2 < t.size(); i += 3) {
        const auto side = [&](const SurfaceVertex& a, const SurfaceVertex& b) { return (double{b.at.x} - x) * (double{a.at.y} - y) - (double{b.at.y} - y) * (double{a.at.x} - x); };  // (from the point: no large numbers)
        const double a = side(t[i], t[i + 1]), b = side(t[i + 1], t[i + 2]), c = side(t[i + 2], t[i]);
        constexpr double e = 1e-3;
        if ((a >= -e && b >= -e && c >= -e) || (a <= e && b <= e && c <= e)) return true;
    }
    return false;
}
}  // namespace

int main() {
    level::Sea sea;
    sea.height = 10, sea.time = 12.5f, sea.mirrored = {3, 0x606650, 1}, sea.shade = 3.6f;
    constexpr float kWave[8][5] = {{0.072f, 0, -0.35f, 0.39f, -1.66f},      {0.067f, 0.79f, -0.53f, -0.19f, -1.73f}, {0.062f, 1.57f, -0.59f, 0.15f, -1.8f}, {0.056f, 2.36f, -0.4f, -0.54f, -1.88f},
                                   {0.026f, 3.14f, 1.31f, -0.63f, -2.78f}, {0.023f, 3.93f, -0.09f, -1.62f, -2.93f}, {0.021f, 4.71f, 0.93f, -1.57f, -3.11f}, {0.018f, 5.5f, 2.07f, 0.3f, -3.33f}};
    float most = 0;
    for (int i = 0; i < 8; ++i) sea.waves[i] = {kWave[i][0], kWave[i][1], kWave[i][2], kWave[i][3], kWave[i][4]}, most += kWave[i][0];

    std::size_t seen = 0, missing = 0, views = 0, odd = 0, largest = 0;
    double ms = 0;
    for (const float pitch : {-1.5707f, -1.2f, -0.6f, -0.2f, 0.0f, 0.3f})
        for (const float roll : {0.0f, 0.4f, 1.7f, 3.1f})
            for (const float wide : {1.33f, 1.78f, 3.56f})
                for (const float over : {0.6f, 3.3f, 60.0f}) {
                    const View v = looking(0.7f + pitch * 3, pitch, roll, 0.6f, wide, over);
                    std::vector<SurfaceVertex> t;
                    std::vector<SurfaceBatch> b;
                    const auto start = std::chrono::steady_clock::now();
                    level::make_sea(sea, v, t, b);
                    ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                    ++views, largest = std::max(largest, t.size() / 3);
                    for (const SurfaceVertex& p : t) odd += !(std::fabs(p.at.z - 10) <= most + 1e-3f) || !(std::hypot(p.uv[0], p.uv[1]) < 1);
                    for (int i = 0; i <= 8; ++i)
                        for (int j = 0; j <= 8; ++j) {
                            const float a = (i / 4.0f - 1) * v.tan_x, c = (j / 4.0f - 1) * v.tan_y;
                            const Vec3 d{v.forward.x + a * v.right.x + c * v.up.x, v.forward.y + a * v.right.y + c * v.up.y, v.forward.z + a * v.right.z + c * v.up.z};
                            if (!(d.z < 0)) continue;
                            const float far = -over / d.z, x = d.x * far, y = d.y * far;
                            if (std::hypot(x, y) > 700) continue;
                            ++seen, missing += !covered(t, v.eye.x + x, v.eye.y + y);
                        }
                }
    std::printf("%zu views, %zu points of water, %zu without sea; at most %zu triangles, %.2f ms each\n", views, seen, missing, largest, ms / static_cast<double>(views));
    check(seen > 3000 && missing == 0, "there is sea wherever the water is seen");
    check(odd == 0, "its points are within the waves' height, the picture's places near its middle");
    std::vector<SurfaceVertex> t;
    std::vector<SurfaceBatch> b;
    level::make_sea(sea, looking(0, -0.2f, 0, 0.6f, 1.78f, -2), t, b);
    check(t.empty() && b.empty(), "none from under the water");
    sea.mirrored.opacity = 0.5f, sea.bottom = {-1, 0x323280, 5 / 128.0f};
    level::make_sea(sea, looking(0, -0.2f, 0, 0.6f, 1.78f, 3), t, b);
    check(b.size() == 2 && b[0].writes_depth && !b[1].writes_depth && b[0].count == b[1].count, "two layers when the first is seen through the second");
    std::printf("%s\n", g_bad == 0 ? "good" : "bad");
    return g_bad != 0;
}
