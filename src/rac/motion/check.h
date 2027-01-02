#pragma once
#include <cstdio>
#include <map>
#include <rac/motion/objects.h>
#include <string>
#include <tuple>

// Whole-step test. Only prepare touches this state. Compare before making the
// next prediction, including holds. Gaps and new identities have no target.
namespace rac::motion {
// Call measure on the actual step before predicting the following one.
// Objects supply class_id for grouping. Reasons must be stable strings.
template <class Joint> class Check {

    uint64_t samples = 0;
    struct Sample {
        std::vector<float> errors;
        float worst = -1;
        uint64_t frame = 0;
        uint32_t moby = 0;
        int joint = -1;
        const char* cause = "";
        void add(uint64_t& samples, float e, uint64_t f, uint32_t m, int j, const char* why) {
            if (!std::isfinite(e)) return;
            errors.push_back(e);
            ++samples;
            if (e > worst) {
                worst = e;
                frame = f;
                moby = m;
                joint = j;
                cause = why;
            }
        }
    };
    using Table = std::map<std::pair<int, std::string>, Sample>;
    Table table;
    struct Prediction {
        glm::mat4 world{1};
        uint32_t first, count, clip, owner;
        const char* reason;
    };
    std::unordered_map<uint64_t, Prediction> predicted;
    std::vector<Joint> joints;
    glm::mat4 camera{1};
    uint64_t target = 0;
    bool held = false;
    float distance(const glm::mat4& a, const glm::mat4& b) { return glm::length(glm::vec3(a[3]) / a[3].w - glm::vec3(b[3]) / b[3].w); }
    float angle(const glm::mat4& a, const glm::mat4& b) {
        // Frobenius distance between rotations = sqrt(8) sin(angle/2).
        // Subtracting the axes first avoids a floor from acos near identity.
        double sum = 0;
        for (int i = 0; i < 3; ++i) {
            const auto d = glm::normalize(glm::dvec3(a[i])) - glm::normalize(glm::dvec3(b[i]));
            sum += glm::dot(d, d);
        }
        return float(glm::degrees(2 * std::asin(std::min(std::sqrt(sum / 8), 1.0))));
    }
    std::map<std::pair<int, std::string>, uint64_t> coverage;
    // Distances in the pictures actually drawn. Keep one step of scalars,
    // including zero motion, until the matching identity is seen again.
    struct Between {
        float pose, body;
        const char* reason;
    };
    struct Picture {
        uint64_t step;
        int thousandths;
        glm::mat4 eye;
        std::unordered_map<uint64_t, Between> objects;
    };
    std::vector<Picture> pictures;
    struct Parts {
        std::vector<float> values;
        std::map<std::string, unsigned> reasons;
        unsigned zero = 0, one = 0;
    };
    std::map<std::tuple<int, int, std::string>, Parts> parts;
    float travel(const Joint* a, const Joint* b, unsigned count) {
        double sum = 0;
        for (unsigned j = 0; j < count; ++j) {
            const auto d = joint_matrix(a[j]) - joint_matrix(b[j]);
            for (int c = 0; c < 4; ++c) sum += glm::length(glm::vec3(d[c]));
        }
        return float(sum / count);
    }
    glm::mat4 start_eye{1};
    void compare_pictures(const auto& objects, const std::vector<Joint>& actual_joints, const auto& prev, uint64_t step, const glm::mat4& actual,
                          bool detail) {
        for (const auto& pic : pictures) {
            if (pic.step + 1 != step || !prev.ok || prev.frame != pic.step) continue;
            auto record = [&](int id, const char* what, float moved, float all, const char* why) {
                if (!(all > .0001f) || !std::isfinite(moved / all)) return;
                auto& p = parts[{id, pic.thousandths, what}];
                float r = moved / all;
                p.values.push_back(r);
                ++samples;
                ++p.reasons[why];
                if (detail)
                    std::printf("[extrap-sample] %llu %d %s %d %.6g %.6g %s\n", static_cast<unsigned long long>(pic.step), id, what, pic.thousandths,
                                r, all, why);
                p.zero += r < .01f;
                p.one += std::abs(r - 1) < .01f;
            };
            record(-1, "camera", distance(start_eye, pic.eye), distance(start_eye, actual), "view");
            record(-1, "turn", angle(start_eye, pic.eye), angle(start_eye, actual), "view");
            for (const auto& x : objects) {
                const auto key = x.key;
                const auto it = pic.objects.find(key);
                const auto old = prev.w.find(key);
                if (it == pic.objects.end() || old == prev.w.end()) continue;
                const auto& b = it->second;
                const auto& a = old->second;
                record(x.class_id, "position", b.body, distance(a.W, x.W), b.reason);
                if (a.joint_count && a.joint_count == x.joint_count)
                    record(x.class_id, "pose", b.pose,
                           travel(prev.joints.data() + a.joint_first, actual_joints.data() + x.joint_first, a.joint_count), b.reason);
            }
        }
        pictures.clear();
        start_eye = actual;
    }

public:
    void measure(const auto& objects, const std::vector<Joint>& actual_joints, const auto& prev, uint64_t step, const glm::mat4& actual,
                 const Limits& cuts, double max_move, auto bind_origin, bool detail = false) {
        compare_pictures(objects, actual_joints, prev, step, actual, detail);
        if (target != step) return;
        if (samples >= 16000000) report(); // long interactive checks: report in bounded windows
        auto& cam = table[{-1, "camera"}];
        const bool jump = distance(camera, actual) > cuts.move || angle(camera, actual) > cuts.degrees;
        const char* why = jump ? "cut-at-target" : held ? "cut/history" : "camera-motion";
        cam.add(samples, distance(camera, actual), step, 0, -1, why);
        table[{-1, "camera-deg"}].add(samples, angle(camera, actual), step, 0, -1, why);
        for (const auto& x : objects) {
            const auto it = predicted.find(x.key);
            if (it == predicted.end()) continue;
            const auto& p = it->second;
            ++coverage[{x.class_id, p.reason}];
            const float err = distance(p.world, x.W);
            const char* cause = jump ? "cut-at-target" : p.clip != x.clip ? "clip-change" : err > max_move ? "jump" : p.reason;
            table[{x.class_id, "body"}].add(samples, err, step, x.id, -1, cause);
            table[{x.class_id, "body-deg"}].add(samples, angle(p.world, x.W), step, x.id, -1, cause);
            if (p.owner) {
                table[{x.class_id, "attachment"}].add(samples, err, step, x.id, -1, cause);
                table[{x.class_id, "attachment-deg"}].add(samples, angle(p.world, x.W), step, x.id, -1, cause);
            }
            if (p.count != x.joint_count) continue;
            for (uint32_t j = 0; j < p.count; ++j) {
                const auto a = joint_matrix(joints[p.first + j]), b = joint_matrix(actual_joints[x.joint_first + j]);
                // Compare joint origins, not skin-matrix translations. Remove
                // the inverse bind and express both in the same body frame.
                const auto bind = bind_origin(x, j);
                const float e = glm::length(glm::vec3(x.W * ((a - b) * bind))) / std::abs(x.W[3].w);
                table[{x.class_id, "joint"}].add(samples, e, step, x.id, j, cause);
                table[{x.class_id, "joint-deg"}].add(samples, angle(a, b), step, x.id, j, cause);
            }
        }
    }
    void predict(uint64_t frame, const auto& objects, const std::vector<Joint>& actual_joints, bool hold, const glm::mat4& eye, bool animate,
                 auto carry) {
        target = frame + 1;
        camera = eye;
        held = hold;
        predicted.clear();
        joints = actual_joints;
        std::unordered_map<uint32_t, const char*> reasons;
        const auto delta = held ? Motion{} : carry(joints, &reasons);
        for (const auto& x : objects) {
            auto it = delta.find(x.id);
            const auto w = it == delta.end() ? x.W : glm::mat4(it->second * glm::dmat4(x.W));
            const char* reason = held ? "camera-hold" : it == delta.end() ? "new/jump" : "body-motion/pose-held";
            if (reasons.count(x.id)) reason = reasons.at(x.id);
            if (!held && x.owner && !x.pending && it != delta.end())
                reason = !animate ? "independent" : x.tip < 0 ? "owner-body" : x.known ? "slot-joint" : "inferred-joint";
            predicted[x.key] = {w, x.joint_first, x.joint_count, x.clip, x.pending ? 0u : x.owner, reason};
        }
    }

    void picture(uint64_t frame, double ahead, const glm::mat4& eye, const auto& objects, const std::vector<Joint>& original,
                 const std::vector<Joint>& posed, const Motion& delta, const Reasons& reasons, auto fallback) {
        auto& pic = pictures.emplace_back(Picture{frame, int(std::lround(1000 * ahead)), eye, {}});
        for (const auto& x : objects) {
            const auto it = delta.find(x.id);
            const auto w = it == delta.end() ? x.W : glm::mat4(it->second * glm::dmat4(x.W));
            const char* why = it == delta.end() ? "new/jump" : fallback(x);
            if (reasons.count(x.id)) why = reasons.at(x.id);
            float pose = 0;
            if (x.joint_count) pose = travel(original.data() + x.joint_first, posed.data() + x.joint_first, x.joint_count);
            pic.objects[x.key] = {pose, distance(x.W, w), why};
        }
    }
    void report() {
        for (auto& [key, count] : coverage)
            std::printf("[extrap-coverage] class=%d %s n=%llu\n", key.first, key.second.c_str(), static_cast<unsigned long long>(count));
        for (auto& [key, s] : table) {
            auto& v = s.errors;
            if (v.empty()) continue;
            std::sort(v.begin(), v.end());
            auto q = [&](size_t pc) { return v[(v.size() - 1) * pc / 100]; };
            std::printf("[extrap-check] class=%d %s n=%zu median=%.7g p90=%.7g p99=%.7g worst=%.7g step=%llu moby=%08x joint=%d reason=%s\n",
                        key.first, key.second.c_str(), v.size(), q(50), q(90), q(99), s.worst, static_cast<unsigned long long>(s.frame), s.moby,
                        s.joint, s.cause);
        }
        for (auto& [key, p] : parts) {
            auto [id, fraction, what] = key;
            auto& v = p.values;
            std::sort(v.begin(), v.end());
            auto q = [&](size_t pc) { return v[(v.size() - 1) * pc / 100]; };
            std::printf("[extrap-part] class=%d %s fraction=%.3f n=%zu median=%.4f p10=%.4f p90=%.4f zero=%u one=%u", id, what.c_str(),
                        fraction / 1000., v.size(), q(50), q(10), q(90), p.zero, p.one);
            for (const auto& [why, count] : p.reasons) std::printf(" %s=%u", why.c_str(), count);
            std::printf("\n");
        }
        parts.clear();
        samples = 0;
        table.clear();
        coverage.clear();
    }
};
} // namespace rac::motion
