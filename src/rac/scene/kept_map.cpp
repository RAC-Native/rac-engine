#include <rac/scene/kept_map.h>

#include <cmath>

namespace rac::scene {

namespace {
float along(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
bool same(const Vec3& a, const Vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
}  // namespace

KeptMap KeptMap::round(const CastView& now, int now_texels) {
    KeptMap k;
    if (now_texels <= 0 || now_texels % kMore != 0) return k;
    const float more = now.side * 2.0f / static_cast<float>(kMore);
    k.box = now;
    k.box.side += more, k.box.towards += more, k.box.away += more;
    k.texels = now_texels + 2 * (now_texels / kMore);
    return k;
}

std::optional<MapWindow> KeptMap::window(const CastView& now, int now_texels) const {
    if (texels == 0 || now_texels <= 0 || !same(now.right, box.right) || !same(now.up, box.up) || !same(now.to_sun, box.to_sun) || now.rows_up != box.rows_up) return {};
    const float texel = 2.0f * now.side / static_cast<float>(now_texels);
    if (std::fabs(texel * static_cast<float>(texels) - 2.0f * box.side) > 0.05f * texel) return {};
    const Vec3 d{now.at.x - box.at.x, now.at.y - box.at.y, now.at.z - box.at.z};
    const float right = along(d, now.right) / texel, up = along(d, now.up) / texel * (now.rows_up ? 1.0f : -1.0f), sun = along(d, now.to_sun);
    const float x = std::round(right), y = std::round(up), room = static_cast<float>((texels - now_texels) / 2);
    if (std::fabs(right - x) > 0.05f || std::fabs(up - y) > 0.05f || std::fabs(x) > room || std::fabs(y) > room) return {};
    if (sun + now.towards > box.towards || sun - now.away < -box.away) return {};
    const float deep = 1.0f / (now.towards + now.away);
    return MapWindow{static_cast<std::int32_t>(room + x), static_cast<std::int32_t>(room + y), (box.towards + box.away) * deep, (now.towards + sun - box.towards) * deep};
}

}  // namespace rac::scene
