#include <rac/scene/keep_casters.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace rac::scene {

namespace {
// Whether a thing can be told in a map, by its sphere (keep_casters)
class Tells {
public:
    Tells(const View& v, const CastView& c, const MapReach& reach)
        : eye_(v.eye), more_(reach.slack * c.side), least_(4.0f * 2.0f * c.side / static_cast<float>(std::max(reach.texels, 1))), most_(reach.most) {
        const Vec3& to_sun = c.to_sun;
        const auto plane = [&](const Vec3& side, float across, float ahead) {
            Vec3 n{side.x * across + v.forward.x * ahead, side.y * across + v.forward.y * ahead, side.z * across + v.forward.z * ahead};
            const float l = std::sqrt(dot(n, n));
            n = {n.x / l, n.y / l, n.z / l};
            return Plane{n, dot(n, to_sun) >= 0.0f};
        };
        planes_ = {plane(v.right, 1, v.tan_x), plane(v.right, -1, v.tan_x), plane(v.up, 1, v.tan_y), plane(v.up, -1, v.tan_y), plane(v.right, 0, 1)};
    }
    bool operator()(const Sphere& s) const {
        if (s.radius < 0.5f * least_ || s.radius > most_) return false;
        const Vec3 at{s.centre.x - eye_.x, s.centre.y - eye_.y, s.centre.z - eye_.z};
        return std::none_of(planes_.begin(), planes_.end(), [&](const Plane& p) { return p.follows && dot(p.in, at) < -s.radius - more_; });
    }

private:
    struct Plane {
        Vec3 in;       // toward the view's inside, unit; all go through the eye
        bool follows;  // a shadow comes no nearer to the inside the farther it falls
    };
    static float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    Vec3 eye_;
    float more_, least_, most_;
    std::array<Plane, 5> planes_;
};

// A list with only the items that `keep` takes, its groups after them. How many
template <class List, class Keep>
std::uint32_t keep_items(List& list, Keep keep) {
    std::uint32_t kept = 0;
    for (auto& g : list.groups) {
        const std::uint32_t first = kept;
        for (std::uint32_t i = g.first; i < g.first + g.count; ++i)
            if (keep(list.items[i])) list.items[kept++] = list.items[i];
        g.first = first, g.count = kept - first;
    }
    list.items.resize(kept);
    std::erase_if(list.groups, [](const auto& g) { return g.count == 0; });
    return kept;
}
}  // namespace

void keep_casters(DrawList& list, std::span<const WorldInstance> instances, const View& v, const CastView& map, const MapReach& reach) {
    const Tells tells(v, map, reach);
    list.visible = keep_items(list, [&](const Item& i) { return tells(instances[i.instance].bounds); });
}

void keep_casters(ObjectList& list, std::span<const Object> objects, const View& v, const CastView& map, const MapReach& reach) {
    const Tells tells(v, map, reach);
    keep_items(list, [&](std::uint32_t i) { return tells(objects[i].bounds); });
}

bool wholly_seen(const View& v, const Sphere& s) {
    const Vec3 d{s.centre.x - v.eye.x, s.centre.y - v.eye.y, s.centre.z - v.eye.z};
    const auto along = [&](const Vec3& a) { return d.x * a.x + d.y * a.y + d.z * a.z; };
    const float z = along(v.forward), r = 1.1f * s.radius;
    const auto inside = [&](float across, float tan) { return tan * z - std::fabs(across) >= std::sqrt(1.0f + tan * tan) * r; };
    return z > r && inside(along(v.right), v.tan_x) && inside(along(v.up), v.tan_y);
}

}  // namespace rac::scene
