#include <rac/motion/camera.h>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>

namespace rac::motion {
void Camera::note(uint64_t frame, const glm::mat4& view) {
    if (!cur.ok || cur.frame != frame) {
        prev2 = prev;
        prev = cur;
    }
    cur = {true, frame, view};
}

bool affine(const glm::dmat4& prev, const glm::dmat4& cur, double gap, double ahead, double max_move, double max_turn_deg, glm::dmat4& out) {
    out = cur;
    if (!(gap > 0.0) || std::fabs(prev[3].w) < 1e-12 || std::fabs(cur[3].w) < 1e-12) return false;
    const glm::dvec3 tp = glm::dvec3(prev[3]) / prev[3].w, tc = glm::dvec3(cur[3]) / cur[3].w;
    const glm::dvec3 v = (tc - tp) / gap;  // (a step's motion)
    if (!(glm::length(v) <= max_move)) return false;
    // the turn from prev to cur: their rotations (the axes made orthonormal, the handedness kept), cur's times prev's inverse
    auto ortho = [](const glm::dmat4& m, glm::dmat3& r) {
        glm::dvec3 a(m[0]), b(m[1]), c(m[2]);
        const double la = glm::length(a);
        if (!(la > 1e-12)) return false;
        a /= la;
        b -= a * glm::dot(a, b);
        const double lb = glm::length(b);
        if (!(lb > 1e-12)) return false;
        b /= lb;
        const glm::dvec3 n = glm::cross(a, b);
        r = glm::dmat3(a, b, glm::dot(n, c) < 0.0 ? -n : n);
        return true;
    };
    glm::dmat3 rp, rc;
    if (!ortho(prev, rp) || !ortho(cur, rc)) return false;
    const glm::dmat3 d = rc * glm::transpose(rp);
    if (!(glm::determinant(d) > 0.5)) return false;
    const glm::dquat q = glm::normalize(glm::quat_cast(d));
    double angle = 2.0 * std::acos(std::min(1.0, std::fabs(q.w)));  // (the shorter way round)
    glm::dvec3 axis(q.x, q.y, q.z);
    if (q.w < 0.0) axis = -axis;
    const double al = glm::length(axis);
    const double k = ahead / gap;  // (steps ahead in the history's steps)
    glm::dmat3 turn(1.0);
    if (al > 1e-12 && angle > 1e-9) {
        if (!(angle / gap <= glm::radians(max_turn_deg))) return false;
        turn = glm::mat3_cast(glm::angleAxis(angle * k, axis / al));
    }
    const glm::dmat3 m = turn * glm::dmat3(cur);
    out = glm::dmat4(m);
    out[3] = glm::dvec4(tc + v * ahead, 1.0);
    return true;
}

static void measure(const glm::dmat4& a, const glm::dmat4& b, double g, double& move, double& turn) {
    move = glm::length(glm::dvec3(b[3]) / b[3].w - glm::dvec3(a[3]) / a[3].w) / g;
    glm::dmat3 ra(a), rb(b);
    for (int i = 0; i < 3; ++i) {
        ra[i] = glm::normalize(ra[i]);
        rb[i] = glm::normalize(rb[i]);
    }
    const glm::dmat3 d = rb * glm::transpose(ra);
    turn = glm::degrees(std::acos(std::clamp((d[0][0] + d[1][1] + d[2][2] - 1.0) * 0.5, -1.0, 1.0))) / g;
}

Result Camera::ready(uint64_t frame) const {
    if (!cur.ok || !prev.ok || cur.frame != frame || prev.frame >= frame) return kExtrapNoHistory;
    if (frame - prev.frame > limits.gap) return kExtrapGap;  // (a long hitch: the motion over it is no step's)
    return kExtrapOk;
}

Result Camera::recorded(uint64_t frame, double fraction, const glm::dmat4* next,
                        double max_move, double max_turn, glm::dmat4& out) const {
    if (auto why = ready(frame); why != kExtrapOk) return why;
    const auto cc = glm::inverse(glm::dmat4(cur.view));
    out = cc;
    if (next) {
        double move, turn;
        measure(cc, *next, 1, move, turn);
        if (move > max_move) return kExtrapMove;
        if (turn > max_turn) return kExtrapTurn;
        if (!affine(*next, cc, 1, -fraction, max_move, max_turn, out)) return kExtrapMove;
    }
    return kExtrapOk;
}

Result Camera::carry(uint64_t frame, double fraction, glm::dmat4& ce) const {
    if (auto why = ready(frame); why != kExtrapOk) return why;
    const double gap = static_cast<double>(frame - prev.frame);
    const glm::dmat4 cp = glm::inverse(glm::dmat4(prev.view)), cc = glm::inverse(glm::dmat4(cur.view));
    double move = 0.0, turn = 0.0;
    measure(cp, cc, gap, move, turn);
    if (move > limits.move) return kExtrapMove;
    if (turn > limits.degrees) return kExtrapTurn;
    if (prev2.ok && prev2.frame < prev.frame && prev.frame - prev2.frame <= limits.gap) {
        double m0 = 0.0, t0 = 0.0;
        measure(glm::inverse(glm::dmat4(prev2.view)), cp, static_cast<double>(prev.frame - prev2.frame), m0, t0);
        if (move > limits.factor * m0 + limits.extra_move) return kExtrapMove;
        if (turn > limits.factor * t0 + limits.extra_degrees) return kExtrapTurn;
    }
    if (!affine(cp, cc, gap, fraction, 1e9, 180.0, ce)) return kExtrapMove;
    return kExtrapOk;
}
} // namespace rac::motion
