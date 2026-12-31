#include <rac/look/tabs.h>

#include <algorithm>
#include <cmath>

namespace rac::look {
namespace {
using scene::Vec3;
Vec3 operator+(Vec3 a, Vec3 b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
Vec3 operator-(Vec3 a, Vec3 b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
Vec3 operator*(Vec3 a, float b) {
    return {a.x * b, a.y * b, a.z * b};
}
float dot(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 transform(const scene::Placement& p, Vec3 a) {
    return p.pos + p.ax * a.x + p.ay * a.y + p.az * a.z;
}

struct Ray {
    Vec3 eye, dir;
    float depth = 1e30f;
    TextureKey key{};

    bool misses(scene::Sphere s) const {
        const auto d = s.centre - eye;
        const auto c = cross(d, dir);
        return s.radius > 0 && dot(c, c) > s.radius * s.radius * dot(dir, dir);
    }
    // Two-sided intersection. The picture's actual detail and placements,
    // before wind, morph and cutout alpha. Mobys use the class's bind pose.
    float triangle(Vec3 a, Vec3 b, Vec3 c) const {
        const auto ab = b - a, ac = c - a, p = cross(dir, ac), t = eye - a, q = cross(t, ab);
        const float det = dot(ab, p);
        if (std::abs(det) < 1e-10f) return -1;
        const float u = dot(t, p) / det, v = dot(dir, q) / det;
        return u >= 0 && v >= 0 && u + v <= 1 ? dot(ac, q) / det : -1;
    }

    template <class Vertex>
    void part(const Catalog::Class& cls, const level::MeshBuilder& mesh, scene::Mesh::Span span, const std::vector<Vertex>& vertices,
              const scene::Placement& place, float scale = 1) {
        for (size_t r = span.first; r < span.first + span.count; ++r) {
            const auto& range = mesh.ranges[r];
            const auto& layers = mesh.arrays[mesh.textures[range.texture].array].layers;
            for (size_t i = range.first_index; i + 2 < range.first_index + range.index_count; i += 3) {
                auto at = [&](size_t k) -> const Vertex& { return vertices[mesh.indices[i + k] + range.vertex_base]; };
                auto pos = [&](size_t k) { return transform(place, at(k).pos * scale); };
                const float d = triangle(pos(0), pos(1), pos(2));
                if (!(d > 0 && d < depth)) continue;
                const auto n = at(0).layer & ((1u << scene::kLayerBits) - 1);
                if (n >= layers.size()) continue;
                const auto l = layers[n];
                if (l.kind != static_cast<unsigned>(cls.kind == 3 ? level::kMobys : cls.kind)) continue;
                int tex = static_cast<int>(l.index);
                if (cls.kind) {
                    const auto it = std::find(cls.slots.begin(), cls.slots.end(), l.index);
                    if (it == cls.slots.end() || *it == 255) continue;
                    tex = static_cast<int>(it - cls.slots.begin());
                }
                depth = d;
                key = {cls.kind, cls.id, tex};
            }
        }
    }
};
} // namespace

TextureKey Picture::pick(const Catalog& catalog, float u, float v, scene::Vec3& hit) const {
    Ray ray{view.eye, view.forward + view.right * ((2 * u - 1) * view.tan_x) + view.up * ((1 - 2 * v) * view.tan_y)};
    for (const auto& group : draws.groups) {
        if (group.cls >= catalog.world.size() || group.part == scene::Part::Far) continue;
        const auto& cls = catalog.world[group.cls];
        const auto& c = model->classes[group.cls];
        for (unsigned j = 0; j < group.count; ++j) {
            const auto i = draws.items[group.first + j].instance;
            const auto m = c.mesh + (cls.kind == 0 ? i - c.first_instance : 0);
            const auto span = model->meshes[m].part[static_cast<unsigned>(group.part)];
            if (!cls.kind)
                ray.part(cls, model->mesh, span, model->mesh.terrain, {});
            else
                ray.part(cls, model->mesh, span, model->mesh.vertices, places[i]);
        }
    }
    if (catalog.models)
        for (const auto& obj : instances) {
            if (obj.kind != 3 || ray.misses(obj.bounds)) continue;
            const auto& models = *catalog.models;
            auto c = models.find(obj.cls);
            if (!c || c->high < 0) continue;
            ray.part(catalog.mobys.at(obj.cls), models.mesh, models.models[c->high].part[0], models.mesh.objects, obj.place, obj.scale);
        }
    if (ray.key.kind >= 0) hit = view.eye + ray.dir * ray.depth;
    return ray.key;
}

void Catalog::bank(int kind, int id, std::span<const formats::Texture> textures, const level::Remap* slots) {
    for (size_t i = 0; i < (slots ? slots->size() : textures.size()); ++i) {
        size_t j = slots ? (*slots)[i] : i;
        if (j >= textures.size() || (slots && (j == 255 || std::find(slots->begin(), slots->end(), j) != slots->begin() + i))) continue;
        const auto& t = textures[j];
        if (!t.width || !t.height || t.mips.empty() || t.mips[0].size() < size_t{t.width} * t.height) continue;
        auto& img = images[{kind, id, static_cast<int>(i)}];
        img.index = static_cast<int>(j);
        for (unsigned y = 0; y < 16; ++y)
            for (unsigned x = 0; x < 16; ++x)
                img.pixels[y * 16 + x] =
                    formats::palette_colour(t, t.mips[0][(y * t.height / 16) * t.width + x * t.width / 16]) | 0xff000000u;
    }
}
} // namespace rac::look
