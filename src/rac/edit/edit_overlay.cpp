// See edit_overlay.h.
#include "rac/edit/edit_overlay.h"

#include <algorithm>
#include <cmath>

namespace rac::edit {

void Overlay::begin(const float view_proj[16], const float rect[4], float picture_w, float picture_h) {
    for (int i = 0; i < 16; ++i) m_[i] = view_proj[i];
    for (int i = 0; i < 4; ++i) rect_[i] = rect[i];
    pw_ = picture_w;
    ph_ = picture_h;
    segs_.clear();
}

void Overlay::to_clip(const float p[3], double out[4]) const {
    for (int r = 0; r < 4; ++r) out[r] = m_[r] * p[0] + m_[4 + r] * p[1] + m_[8 + r] * p[2] + m_[12 + r];
}

float Overlay::depth(const float p[3]) const {
    double c[4];
    to_clip(p, c);
    return static_cast<float>(c[3]);
}

bool Overlay::project(const float p[3], float& x, float& y) const {
    double c[4];
    to_clip(p, c);
    if (c[2] < -c[3] || c[3] <= 0.0) return false;
    x = static_cast<float>(rect_[0] + (c[0] / c[3] * 0.5 + 0.5) * rect_[2]);
    y = static_cast<float>(rect_[1] + (0.5 - c[1] / c[3] * 0.5) * rect_[3]);
    return true;
}

// The part of a segment in front of the near plane (z >= -w, GL's), then on the picture: its ends projected, the part
// inside the picture's rectangle kept (Liang-Barsky)
void Overlay::clip_line(const double a[4], const double b[4], std::uint32_t rgba, float width) {
    const double da = a[2] + a[3], db = b[2] + b[3];  // (>= 0 in front of the near plane)
    if (da < 0.0 && db < 0.0) return;
    double p[4], q[4];
    for (int k = 0; k < 4; ++k) p[k] = a[k], q[k] = b[k];
    if (da < 0.0 || db < 0.0) {
        const double t = da / (da - db);
        double* cut = da < 0.0 ? p : q;
        for (int k = 0; k < 4; ++k) cut[k] = a[k] + (b[k] - a[k]) * t;
    }
    if (p[3] <= 1e-9 || q[3] <= 1e-9) return;
    double x0 = rect_[0] + (p[0] / p[3] * 0.5 + 0.5) * rect_[2], y0 = rect_[1] + (0.5 - p[1] / p[3] * 0.5) * rect_[3];
    double x1 = rect_[0] + (q[0] / q[3] * 0.5 + 0.5) * rect_[2], y1 = rect_[1] + (0.5 - q[1] / q[3] * 0.5) * rect_[3];
    double t0 = 0.0, t1 = 1.0;
    const double dx = x1 - x0, dy = y1 - y0;
    const double pp[4] = {-dx, dx, -dy, dy}, qq[4] = {x0, pw_ - x0, y0, ph_ - y0};
    for (int i = 0; i < 4; ++i) {
        if (pp[i] == 0.0) {
            if (qq[i] < 0.0) return;
            continue;
        }
        const double r = qq[i] / pp[i];
        if (pp[i] < 0.0) t0 = std::max(t0, r);
        else t1 = std::min(t1, r);
        if (t0 > t1) return;
    }
    Segment s;
    s.x0 = static_cast<float>(x0 + dx * t0), s.y0 = static_cast<float>(y0 + dy * t0);
    s.x1 = static_cast<float>(x0 + dx * t1), s.y1 = static_cast<float>(y0 + dy * t1);
    s.rgba = rgba;
    s.width = width;
    segs_.push_back(s);
}

void Overlay::line(const float a[3], const float b[3], std::uint32_t rgba, float width) {
    double ca[4], cb[4];
    to_clip(a, ca);
    to_clip(b, cb);
    clip_line(ca, cb, rgba, width);
}

void Overlay::box(const float lo[3], const float hi[3], std::uint32_t rgba, float width) {
    float c[8][3];
    for (int k = 0; k < 8; ++k) {
        c[k][0] = k & 1 ? hi[0] : lo[0];
        c[k][1] = k & 2 ? hi[1] : lo[1];
        c[k][2] = k & 4 ? hi[2] : lo[2];
    }
    for (int a = 0; a < 8; ++a)
        for (int bit = 1; bit < 8; bit <<= 1)
            if ((a & bit) == 0) line(c[a], c[a | bit], rgba, width);
}

void Overlay::sphere(const float centre[3], float radius, std::uint32_t rgba, float width, int steps) {
    if (!(radius > 0.0f) || steps < 3) return;
    const double kTau = 6.28318530717958647692;
    for (int axis = 0; axis < 3; ++axis) {
        const int u = (axis + 1) % 3, v = (axis + 2) % 3;
        float prev[3] = {centre[0], centre[1], centre[2]};
        prev[u] += radius;
        for (int i = 1; i <= steps; ++i) {
            const double a = kTau * i / steps;
            float p[3] = {centre[0], centre[1], centre[2]};
            p[u] += static_cast<float>(radius * std::cos(a));
            p[v] += static_cast<float>(radius * std::sin(a));
            line(prev, p, rgba, width);
            for (int k = 0; k < 3; ++k) prev[k] = p[k];
        }
    }
}

void Overlay::path(const std::vector<std::array<float, 3>>& points, std::uint32_t rgba, float width) {
    for (size_t i = 1; i < points.size(); ++i) line(points[i - 1].data(), points[i].data(), rgba, width);
}

void Overlay::gizmo(const float at[3], float size, float width) {
    if (!(size > 0.0f)) return;
    const std::uint32_t col[3] = {colour::kAxisX, colour::kAxisY, colour::kAxisZ};
    for (int axis = 0; axis < 3; ++axis) {
        float tip[3] = {at[0], at[1], at[2]};
        tip[axis] += size;
        line(at, tip, col[axis], width);
        // (the head: two strokes back from the tip, in the plane of this axis and the next)
        const int side = axis == 2 ? 0 : (axis + 1) % 3;
        for (int s = -1; s <= 1; s += 2) {
            float h[3] = {tip[0], tip[1], tip[2]};
            h[axis] -= size * 0.2f;
            h[side] += s * size * 0.08f;
            line(tip, h, col[axis], width);
        }
    }
    const float q = size / 3.0f;
    const float c[4][3] = {{at[0] + q * 0.5f, at[1] + q * 0.5f, at[2]},
                           {at[0] + q * 1.5f, at[1] + q * 0.5f, at[2]},
                           {at[0] + q * 1.5f, at[1] + q * 1.5f, at[2]},
                           {at[0] + q * 0.5f, at[1] + q * 1.5f, at[2]}};
    for (int i = 0; i < 4; ++i) line(c[i], c[(i + 1) % 4], colour::kPlane, width * 0.75f);
}

}  // namespace rac::edit
