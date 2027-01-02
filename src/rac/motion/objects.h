#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>
#include <rac/motion/camera.h>
#include <unordered_map>
#include <vector>

namespace rac::motion {
// id connects parts and owners within a draw list. key must also distinguish
// reused ids across steps. Joint ranges index a flat array of four-row matrices.
struct Body {
    uint64_t key = 0, clock = 0;
    uint32_t id = 0, owner = 0, pose = 0, clip = 0;
    uint32_t joint_first = 0, joint_count = 0;
    glm::mat4 W{1};
    int tip = -1;
    bool known = false, pending = false;
    const char* hold = "disabled";
};
using Motion = std::unordered_map<uint32_t, glm::dmat4>;
using Reasons = std::unordered_map<uint32_t, const char*>;
inline glm::dvec3 origin(const glm::dmat4& m) {
    return glm::dvec3(m[3]) / m[3].w;
}
template <class Joint> glm::mat4 joint_matrix(const Joint& J) {
    glm::mat4 m(1);
    for (int r = 0; r < 4; ++r) m[r] = glm::vec4(J.r[r].x, J.r[r].y, J.r[r].z, r == 3 ? 1.f : 0.f);
    return m;
}

template <class Joint> class Objects {
    struct Step {
        bool ok = false;
        uint64_t frame = 0;
        std::unordered_map<uint64_t, Body> w;
        std::unordered_map<uint32_t, size_t> by_id;
        std::vector<Joint> joints;
    } prev, cur;
    std::vector<Joint> target;
    static glm::dmat4 joint_world(const Body& x, const std::vector<Joint>& joints, uint32_t j) {
        return glm::dmat4(x.W) * glm::dmat4(joint_matrix(joints[x.joint_first + j]));
    }
    // Other carried objects: require a moving child with a fixed offset in
    // one moving joint's space. A stationary neighbourhood proves nothing.
    // A skinning matrix includes the inverse bind, which cancels in the delta.
    void find_links(auto& objects) {
        if (!prev.ok || cur.frame != prev.frame + 1) return;
        for (auto& x : objects) {
            auto found = prev.w.find(x.key);
            if (found == prev.w.end() || x.tip >= 0) continue;
            const auto point = origin(x.W);
            const auto old = origin(found->second.W);
            const auto travel = glm::length(point - old);
            if (!(travel > 0.004 && travel < 3)) continue;
            double best = std::min(travel * 0.1, 0.002);
            for (const auto& y : objects) {
                if (y.id == x.id || y.owner == x.id || y.joint_count < 2 || (x.known && y.id != x.owner)) continue;
                if (glm::length(origin(y.W) - point) > 4) continue;
                auto last = prev.w.find(y.key);
                if (last == prev.w.end() || y.joint_count != last->second.joint_count) continue;
                const auto body = glm::dmat4(last->second.W);
                if (!(std::abs(glm::determinant(body)) > 1e-18)) continue;
                if (glm::length(origin(glm::dmat4(y.W) * glm::inverse(body) * glm::dmat4(found->second.W)) - point) < .003) continue;
                for (uint32_t j = 0; j < y.joint_count; ++j) {
                    const auto before = joint_world(last->second, prev.joints, j);
                    if (!(std::abs(glm::determinant(before)) > 1e-18)) continue;
                    const auto now = joint_world(y, cur.joints, j);
                    const auto expected = now * glm::inverse(before) * glm::dmat4(found->second.W);
                    const double err = glm::length(origin(expected) - point);
                    if (!(err < best)) continue;
                    double rotation = 0;
                    for (int k = 0; k < 3; ++k) rotation += glm::length(glm::normalize(glm::dvec3(expected[k])) - glm::normalize(glm::dvec3(x.W[k])));
                    if (!(rotation < .003)) continue;
                    best = err;
                    x.owner = y.id;
                    x.tip = static_cast<int>(j);
                }
            }
            // Confirm an inferred relationship twice before using it.
            if (!x.known && (x.owner != found->second.owner || x.tip != found->second.tip)) x.pending = true;
        }
    }

    void follow_links(const auto& objects, Motion& delta, const std::vector<Joint>& posed) {
        // Resolve the owner's motion first, independent of draw order. A cycle,
        // a missing owner or a new identity anywhere in the chain holds it.
        std::unordered_map<uint32_t, bool> done;
        auto resolve = [&](auto&& self, const Body& child, unsigned depth) -> bool {
            if (!delta.count(child.id) || depth > 8) return false;
            if (!child.owner || child.pending) return true;
            if (auto i = done.find(child.id); i != done.end()) return i->second;
            done[child.id] = false;
            const auto owner = cur.by_id.find(child.owner);
            if (owner == cur.by_id.end()) return false;
            const auto& x = objects[owner->second];
            if (!self(self, x, depth + 1)) return false;
            auto change = delta.at(child.owner);
            if (uint32_t(child.tip) < x.joint_count) {
                const auto old = joint_world(x, cur.joints, child.tip);
                if (std::abs(glm::determinant(old)) > 1e-18) {
                    const auto moved = change * joint_world(x, posed, child.tip) * glm::inverse(old);
                    const auto d = glm::length(origin(moved * glm::dmat4(child.W)) - origin(change * glm::dmat4(child.W)));
                    if (d < 1.5) change = moved;
                }
            }
            delta.at(child.id) = change;
            done[child.id] = true;
            return true;
        };
        for (const auto& child : objects)
            if (child.owner && !resolve(resolve, child, 0)) delta.erase(child.id);
    }

    // A nearly static key can give a larger rounding change in the VU
    // operations at a partial time than over the entire step.
    // For tiny axis changes, distribute the predicted endpoint's
    // rounding evenly. Larger turns always use the local joint solver.
    void refine_small_motion(const Body& x, uint32_t previous, float fraction, Joint* out, auto sample) {
        const auto* start = cur.joints.data() + x.joint_first;
        auto tiny = [&](const Joint* pose) {
            for (unsigned j = 0; j < x.joint_count; ++j) {
                const auto d = joint_matrix(pose[j]) - joint_matrix(start[j]);
                for (int c = 0; c < 4; ++c) {
                    const auto v = glm::vec3(d[c]);
                    if (glm::dot(v, v) > (c == 3 ? 64.f : 1.6e-5f)) return false;
                }
            }
            return true;
        };
        if (!tiny(out)) return;
        target.assign(start, start + x.joint_count);
        const auto* path = sample(x.pose, previous, false, 1, target.data());
        if (!std::strcmp(path, "clock-hold")) return;
        if (!tiny(target.data())) return;
        for (unsigned j = 0; j < x.joint_count; ++j)
            for (int k = 0; k < 4; ++k) {
                const auto& a = start[j].r[k];
                const auto& b = target[j].r[k];
                auto& v = out[j].r[k];
                v.x = std::lerp(a.x, b.x, fraction);
                v.y = std::lerp(a.y, b.y, fraction);
                v.z = std::lerp(a.z, b.z, fraction);
            }
    }

public:
    const auto& previous() const { return prev; }
    const auto& current() const { return cur; }
    void clear() { prev.ok = cur.ok = false; }

    void note(uint64_t frame, bool valid, auto& objects, const std::vector<Joint>& joints) {
        if (!(cur.ok && cur.frame == frame)) std::swap(prev, cur);
        cur.ok = valid;
        cur.frame = frame;
        cur.w.clear();
        cur.by_id.clear();
        if (!valid) return;
        cur.joints = joints;
        find_links(objects);
        for (size_t i = 0; i < objects.size(); ++i) {
            const auto& x = objects[i];
            cur.w[x.key] = x;
            cur.by_id[x.id] = i;
        }
    }

    // posed starts as the step's joints. The optional recorded displacement
    // replaces the observed velocity. Each pose sample starts from its job.
    Motion carry(const auto& objects, uint64_t frame, double ahead, std::vector<Joint>& posed, Reasons* reasons, uint64_t max_gap, double max_move,
                 double max_turn, bool animate, auto displacement, auto sample) {
        Motion delta;
        if (cur.ok && prev.ok && cur.frame == frame && prev.frame < frame && frame - prev.frame <= max_gap) {
            const double gap = static_cast<double>(frame - prev.frame);
            for (const Body& x : objects) {
                const auto it = prev.w.find(x.key);
                if (it == prev.w.end()) continue;
                glm::dmat4 we;
                const glm::dmat4 wc(x.W);
                if (const auto* actor = displacement(x.id)) {
                    we = wc;
                    we[3] += glm::dvec4(*actor, 0) * ahead * wc[3].w;
                } else if (!affine(glm::dmat4(it->second.W), wc, gap, ahead, max_move, max_turn, we))
                    continue;
                if (std::fabs(glm::determinant(wc)) < 1e-18) continue;
                delta[x.id] = we * glm::inverse(wc);
                if (reasons) (*reasons)[x.id] = gap == 1 ? x.hold : "gap";
                if (animate && gap == 1 && ahead > 0 && x.pose && x.joint_first + x.joint_count <= posed.size()) {
                    // Some scripts leave speed and rate set while the clock is
                    // stopped. Wait for a real advance before moving those joints.
                    const bool stopped = x.clock == it->second.clock;
                    const char* why = sample(x.pose, it->second.pose, stopped, float(ahead), posed.data() + x.joint_first);
                    if (ahead < 1 && (!std::strcmp(why, "key") || !std::strcmp(why, "blend") || !std::strcmp(why, "boundary")))
                        refine_small_motion(x, it->second.pose, float(ahead), posed.data() + x.joint_first, sample);
                    if (reasons) (*reasons)[x.id] = why;
                }
            }
        }
        if (animate) follow_links(objects, delta, posed);
        return delta;
    }
};
} // namespace rac::motion
