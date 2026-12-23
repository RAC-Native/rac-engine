// rac/scene/shaders/model_light.glsl on the CPU: the file itself, its `out` parameters made references by run.sh, with glm's types for
// GLSL's. Its light on a vertex's normal is the games' vertex light; between the vertices it is the light of the normal there.
#include <glm/glm.hpp>

#include <cmath>
#include <cstdio>

using namespace glm;
#include "model_light.inc"

static int bad = 0;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            std::printf("FAILED line %d: %s\n", __LINE__, #c); \
            ++bad; \
        } \
    } while (0)
static bool near(vec3 a, vec3 b) { return length(a - b) < 1e-5f; }

int main() {
    const vec3 dir[3] = {normalize(vec3(1, 2, 3)), normalize(vec3(-2, 0.5, 1)), normalize(vec3(0, -1, -1))};
    const vec3 col[3] = {vec3(0.8, 0.7, 0.5), vec3(0.2, 0.3, 0.4), vec3(0.1, 0.05, 0.0)};
    ModelLight l;
    l.to_light = transpose(mat3(dir[0], dir[1], dir[2]));
    l.colour = mat3(col[0], col[1], col[2]);
    l.wrap = vec3(0.0, 0.25, 1.0);
    l.ambient = vec3(0.1, 0.12, 0.2);
    for (int i = 0; i < 200; ++i) {
        const float a = 0.37f * i, z = -1.0f + 0.01f * i, r = std::sqrt(std::max(0.0f, 1.0f - z * z));
        const vec3 n(r * std::cos(a), r * std::sin(a), z);
        vec3 want = l.ambient, rest = l.ambient, lit, unkeyed;
        for (int k = 0; k < 3; ++k) {
            const float d = dot(dir[k], n);
            const vec3 t = col[k] * std::max(d, -d * l.wrap[k]);
            want += t;
            if (k > 0) rest += t;
        }
        model_light(l, n, lit, unkeyed);
        CHECK(near(lit, want));
        CHECK(near(unkeyed, rest));
    }
    // a light in the middle of a face that no corner has: what the vertices' colours miss
    vec3 lit, unkeyed, corner, u;
    const vec3 side = normalize(cross(dir[0], vec3(0, 0, 1)));
    model_light(l, dir[0], lit, unkeyed);
    model_light(l, normalize(dir[0] + side), corner, u);
    CHECK((lit - unkeyed).x > (corner - u).x);
    // the normal: a unit, on the seen side; the face's own where there is none
    const vec3 face(0, 0, 1);
    CHECK(near(model_normal(vec3(0, 3, 4), face), vec3(0, 0.6, 0.8)));
    CHECK(near(model_normal(vec3(0, 3, -4), face), vec3(0, -0.6, 0.8)));
    CHECK(near(model_normal(vec3(0), face), face));
    std::printf(bad != 0 ? "model_light: %d FAILED\n" : "model_light: OK\n", bad);
    return bad != 0;
}
