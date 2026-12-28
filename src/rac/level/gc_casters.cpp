#include <rac/level/gc_casters.h>

#include <cmath>
#include <cstddef>
#include <cstring>
#include <utility>

namespace rac::level {

namespace {
constexpr std::uint32_t kMostMobys = 0x4000;  // (a list without its end)
constexpr std::uint32_t kRecord = 0x100;
constexpr float kNoLight[8][4] = {};
float length(const scene::Vec3& a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
}  // namespace

void GcMobyCasters::load(std::shared_ptr<const MobyModels> models) {
    models_ = std::move(models);
    noting_ = false;
    drawn_.clear(), poses_.clear(), last_.clear();
}

void GcMobyCasters::begin() {
    drawn_.clear();
    noting_ = models_ != nullptr;
}

void GcMobyCasters::posed(std::uint32_t moby, std::uint32_t cls, std::span<const float> joints) {
    if (!noting_ || joints.size() < 16) return;
    Pose& p = poses_[moby];
    p.cls = cls;
    p.joints.assign(joints.begin(), joints.end());
    last_[cls] = moby;
}

const GcMobyCasters::Pose* GcMobyCasters::pose_of(std::uint32_t moby, std::uint32_t cls) const {
    if (const auto own = poses_.find(moby); own != poses_.end() && own->second.cls == cls) return &own->second;
    const auto other = last_.find(cls);  // (not drawn yet: as another of its class was)
    if (other == last_.end()) return nullptr;
    const auto its = poses_.find(other->second);
    return its != poses_.end() && its->second.cls == cls ? &its->second : nullptr;
}

void GcMobyCasters::put(std::span<const std::uint8_t> memory, std::uint32_t first, const scene::View& v, const MobyRules& rules, CastFrame& out) {
    if (!std::exchange(noting_, false)) return;
    out.moby_models = models_;
    std::size_t at = first;
    for (std::uint32_t n = 0; n < kMostMobys && first != 0 && at + kRecord <= memory.size(); ++n, at += kRecord) {
        const auto get = [&]<class T>(std::uint32_t offset, T value) {
            std::memcpy(&value, &memory[at + offset], sizeof value);
            return value;
        };
        // +0x20 its state (-1: the list's end, under 0: not there), +0x23 its fade, +0x24 its class, +0x32 its draw distance, +0x34 flags
        // (0x81: hidden), +0x36 its zone's groups, +0x62 the distance of its simpler mesh, +0x7c under 0: only some of its class's packets
        const auto state = get(0x20, std::int8_t{});
        if (state == -1) break;
        if (state < 0) continue;
        // (what the game never draws wherever the view is; and faded so far that the alpha test keeps none of it)
        if ((get(0x34, std::uint16_t{}) & 0x81u) != 0 || get(0x36, std::uint8_t{}) == 0 || get(0x32, std::int16_t{}) <= 0 || get(0x23, std::uint8_t{}) < rules.least_fade) continue;
        if (get(0x7c, std::int16_t{}) < 0) continue;  // (a broken thing's pieces)
        const auto cls = get(0x24, std::uint32_t{});
        if (cls == 0) continue;
        const std::uint32_t own = get(rules.layout.number, std::uint16_t{});
        const MobyModels::Class* model = models_->find(rules.wears != nullptr ? rules.wears(cls, own) : own);
        if (model == nullptr || model->high < 0) continue;

        const auto moby = static_cast<std::uint32_t>(at);
        scene::Object o = moby_object(memory, moby, model->high, kNoLight, {}, out.joints, rules.layout);
        const float away = length({o.bounds.centre.x - v.eye.x, o.bounds.centre.y - v.eye.y, o.bounds.centre.z - v.eye.z});
        // (one that was never near enough to be updated may have no place yet)
        if (!(o.bounds.radius > 0.0f) || !(length(o.place.ax) > 0.0f) || !(away - o.bounds.radius < rules.reach)) continue;
        if (!rules.all && drawn_.contains(moby) && (!rules.clipped || scene::wholly_seen(v, o.bounds))) continue;

        if (model->joints != 0) {
            if (const Pose* pose = pose_of(moby, cls)) {
                o.first_joint = static_cast<std::uint32_t>(out.joints.size());
                o.joint_count = static_cast<std::uint16_t>(pose->joints.size() / 16);
                for (std::size_t j = 0; j + 16 <= pose->joints.size(); j += 16) {
                    const float* r = &pose->joints[j];
                    out.joints.push_back({{r[0], r[1], r[2]}, {r[4], r[5], r[6]}, {r[8], r[9], r[10]}, {r[12], r[13], r[14]}});
                }
            } else if (model->joints > 1) {
                continue;  // (what moves has no pose to stand in until one of its class is drawn; with one joint, as it was made)
            }
        }
        if (model->low >= 0 && away > static_cast<float>(get(0x62, std::uint8_t{}))) o.model = static_cast<std::uint32_t>(model->low);
        o.opacity = 1.0f;
        out.mobys.push_back(o);
    }
}

}  // namespace rac::level
