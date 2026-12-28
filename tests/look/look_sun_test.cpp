// tests/look: rac/look's sun, cascades and rays against RAC1's own sums (its mrp_lighting.cpp at d80fb6e, with glm as it has them).
// The sun and the rays: the same bits. The cascades: the same boxes, their matrices within a rounding (RAC1's view came from the inverse
// of its matrix in doubles, here from its axes).
#include <rac/look/cascades.h>
#include <rac/look/rays.h>
#include <rac/look/sun.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <cstdio>
#include <cstring>
#include <random>

using namespace rac;
using scene::Vec3;

static int g_bad = 0, g_checks = 0;
#define CHECK(x) (++g_checks, (x) ? void() : (++g_bad, void(std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x))))

static bool same(float a, float b) { return std::memcmp(&a, &b, 4) == 0; }
static bool same(const Vec3& a, const glm::vec3& b) { return same(a.x, b.x) && same(a.y, b.y) && same(a.z, b.z); }
static bool near_(float a, float b, float e) { return std::fabs(a - b) <= e; }

namespace rac1 {  // ---- what RAC1 has
struct SetSun {
    glm::vec3 dir{0.0f, 0.0f, 1.0f};
    float weight = 0.0f;
    bool ok = false;
    glm::vec4 key{0.0f};
};
static SetSun set_sun(const float* base) {
    SetSun r;
    float lum[2], best = 0.0f;
    glm::vec3 dir[2];
    for (uint32_t l = 0; l < 2; ++l) {
        const float *c = base + 8 * l, *d = c + 4;
        lum[l] = std::max({c[0], c[1], c[2], 0.0f});
        dir[l] = glm::vec3(-d[0], -d[1], -d[2]);
        best = std::max(best, lum[l]);
    }
    int pick = -1;
    for (int l = 0; l < 2; ++l) {
        const float n = glm::length(dir[l]);
        if (!(n > 1e-3f) || dir[l].z < 0.2f * n || !(lum[l] > 0.0f)) continue;
        if (pick < 0 || lum[l] > lum[pick]) pick = l;
    }
    if (pick < 0 || !(best > 0.0f)) return r;
    r.dir = glm::normalize(dir[pick]);
    r.weight = lum[pick] / best;
    r.ok = true;
    const float* c = base + 8 * pick;
    r.key = glm::vec4(std::max(c[0], 0.0f), std::max(c[1], 0.0f), std::max(c[2], 0.0f), std::clamp(c[3], 0.0f, 1.0f));
    return r;
}
static glm::vec3 game_sun(const float* sets, uint32_t a, uint32_t b, float w, bool zone_dir, float* weight, glm::vec4* key) {
    *weight = 1.0f;
    *key = glm::vec4(0.0f);
    if (a > 15) a = 0;
    if (b > 15) b = a;
    if (a == 15) a = b = 0;
    const SetSun s0 = set_sun(sets), sa = set_sun(sets + 16 * a), sb = set_sun(sets + 16 * b);
    if (!zone_dir && s0.ok) {
        const float wa = sa.ok ? sa.weight : 0.0f, wb = sb.ok ? sb.weight : 0.0f;
        *weight = wa + (wb - wa) * w;
        *key = s0.key;
        return s0.dir;
    }
    if (sa.ok && sb.ok) {
        *weight = sa.weight + (sb.weight - sa.weight) * w;
        *key = sa.key + (sb.key - sa.key) * w;
        return glm::normalize(sa.dir + (sb.dir - sa.dir) * w);
    }
    if (sa.ok || sb.ok) {
        const SetSun& s1 = sa.ok ? sa : sb;
        *weight = s1.weight * (sa.ok ? 1.0f - w : w);
        *key = s1.key;
        return s1.dir;
    }
    *weight = 0.0f;
    return glm::normalize(glm::vec3(0.4f, -0.85f, 0.35f));
}
struct Ease {
    glm::vec3 cur{0.0f, 0.0f, 1.0f};
    float curw = 0.0f;
    glm::vec4 curkey{0.0f};
    glm::vec3 curkey_dir{0.0f, 0.0f, 1.0f};
    void step(const glm::vec3& target, float tw, const glm::vec4& tkey, const glm::vec3& tkey_dir) {
        curkey += (tkey - curkey) * 0.1f;
        const glm::vec3 kd = curkey_dir + (tkey_dir - curkey_dir) * 0.1f;
        if (glm::dot(kd, kd) > 1e-6f) curkey_dir = glm::normalize(kd);
        curw += std::clamp(tw - curw, -1.0f / 30.0f, 1.0f / 30.0f);
        if (curw <= 0.02f) {
            cur = target;
        } else {
            const float c = std::clamp(glm::dot(cur, target), -1.0f, 1.0f), ang = std::acos(c), step = glm::radians(1.0f);
            if (ang <= step) cur = target;
            else cur = glm::normalize(cur * std::sin(ang - step) / std::sin(ang) + target * std::sin(step) / std::sin(ang));
        }
    }
};
struct Cache {
    bool valid = false;
    glm::vec3 lc{0.0f}, prev{0.0f};
    float R = 0, back = 0;
    int res = 0;
};
struct Fit {
    Cache cache[3];
    glm::mat4 vp[3], tex[3];
    float texel[3];
    bool refresh[3], want = false;
    void run(const glm::mat4& inv_view, const glm::vec3& cam, float tx, float ty, const glm::vec3& sun, int res, bool high, bool keep) {
        const float splits[3] = {18.0f, 60.0f, 220.0f};
        const glm::vec3 up = std::fabs(sun.z) > 0.95f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
        float near_d = 0.1f;
        want = !keep;
        for (int k = 0; k < 3; ++k) {
            const float far_d = splits[k];
            glm::vec3 c(0.0f), pts[8];
            int n = 0;
            for (float d : {near_d, far_d})
                for (int sy = -1; sy <= 1; sy += 2)
                    for (int sx = -1; sx <= 1; sx += 2) {
                        pts[n] = glm::vec3(inv_view * glm::vec4(static_cast<float>(sx) * d * tx, static_cast<float>(sy) * d * ty, -d, 1.0f));
                        c += pts[n++];
                    }
            c /= 8.0f;
            float r = 0.0f;
            for (const glm::vec3& p : pts) r = std::max(r, glm::length(p - c));
            r = std::ceil(r * 1.05f);
            const glm::mat4 lv0 = glm::lookAt(glm::vec3(0.0f), -sun, up);
            const int cres = high && k > 0 ? res / 2 : res;
            const glm::vec3 lc0 = glm::vec3(lv0 * glm::vec4(c, 1.0f));
            float R = r, back = 0.0f;
            glm::vec3 lc = lc0;
            refresh[k] = true;
            if (keep) {
                Cache& ca = cache[k];
                R = std::ceil(r * 1.25f);
                const float slack = R - (glm::length(lc0 - ca.lc) + r);
                if (ca.valid && ca.res == cres && ca.R == R && slack >= 0.0f) refresh[k] = false, lc = ca.lc, back = ca.back;
                const float speed = ca.valid ? glm::length(lc0 - ca.prev) : R;
                ca.prev = lc0;
                want = want || !ca.valid || slack < 4.0f * speed + 0.02f * R;
            }
            const float tl = 2.0f * R / static_cast<float>(cres);
            if (refresh[k]) {
                back = R + 400.0f + glm::length(c - cam) + (keep ? R : 0.0f);
                lc.x = std::floor(lc.x / tl) * tl;
                lc.y = std::floor(lc.y / tl) * tl;
                if (keep) cache[k] = {true, lc, lc0, R, back, cres};
            }
            const glm::mat4 lv = glm::translate(glm::mat4(1.0f), -lc) * lv0;
            const glm::mat4 lp = glm::ortho(-R, R, -R, R, -back, R);
            vp[k] = lp * lv;
            const glm::mat4 bias = glm::translate(glm::mat4(1.0f), glm::vec3(0.5f)) * glm::scale(glm::mat4(1.0f), glm::vec3(0.5f));
            tex[k] = bias * vp[k];
            texel[k] = std::max(tl, 0.018f);
            near_d = far_d * 0.9f;
        }
    }
};
}  // namespace rac1

static void test_sun(std::mt19937& g) {
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    for (int n = 0; n < 4000; ++n) {
        float sets[256];
        for (float& f : sets) f = u(g) * 2.0f;
        if (n % 3 == 0)  // (dark lights, unset ones)
            for (int s = 0; s < 16; ++s)
                if (g() % 2) std::fill(sets + 16 * s + 8, sets + 16 * s + 16, 0.0f);
        if (n % 5 == 0) std::fill(sets, sets + 16, 0.0f);  // (no outdoors)
        const auto a = static_cast<unsigned>(g() % 20), b = static_cast<unsigned>(g() % 20);
        const float w = static_cast<float>(g() % 256) / 256.0f;
        const bool turn = n % 2 != 0;
        float rw;
        glm::vec4 rk;
        const glm::vec3 rd = rac1::game_sun(sets, a, b, w, turn, &rw, &rk);
        const look::Sun s = look::level_sun(sets, a, b, w, turn);
        CHECK(same(s.to, rd) && same(s.weight, rw));
        CHECK(same(s.key[0], rk.x) && same(s.key[1], rk.y) && same(s.key[2], rk.z) && same(s.key[3], rk.w));
    }
    // straight down, its light half as strong as the one from below: that share is its weight
    float set[256] = {0, 0, 1, 0, 0, 0, 1, 0, .5f, .25f, 0, .2f, 0, 0, -1, 0};
    const look::Sun s = look::set_sun(set);
    CHECK(s.ok && s.weight == 0.5f && s.to.z == 1.0f && s.key[0] == 0.5f && s.key[3] == 0.2f);
}

static void test_ease(std::mt19937& g) {
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    look::SunEase e;
    rac1::Ease r;
    look::Sun t;
    glm::vec3 td;
    for (int n = 0; n < 3000; ++n) {
        if (n % 100 == 0) {
            td = glm::normalize(glm::vec3(u(g), u(g), 0.3f + std::fabs(u(g))));
            t.to = {td.x, td.y, td.z};
            t.weight = n % 300 == 0 ? 0.0f : std::fabs(u(g));
            for (float& k : t.key) k = std::fabs(u(g));
        }
        e.step(t, t.to);
        r.step(td, t.weight, {t.key[0], t.key[1], t.key[2], t.key[3]}, td);
        CHECK(same(e.to, r.cur) && same(e.weight, r.curw) && same(e.key_to, r.curkey_dir) && same(e.key[1], r.curkey.y));
    }
}

static void test_cascades(std::mt19937& g) {
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    int kept = 0, drawn = 0;
    for (int run = 0; run < 60; ++run) {
        const bool keep = run % 3 != 0, high = run % 2 != 0;
        const int res = high ? 4096 : 2048;
        const glm::vec3 sun = run % 7 == 0 ? glm::normalize(glm::vec3(0.05f, 0.02f, 1.0f)) : glm::normalize(glm::vec3(u(g), u(g), 0.25f + std::fabs(u(g))));
        const float tx = 0.6f + 0.6f * std::fabs(u(g)), ty = 0.45f;
        look::CascadeFit fit;
        rac1::Fit was;
        glm::vec3 eye(u(g) * 300, u(g) * 300, u(g) * 60);
        float yaw = u(g) * 3, pitch = u(g) * 0.5f;
        for (int f = 0; f < 120; ++f) {
            eye += glm::vec3(u(g), u(g), u(g) * 0.2f) * 0.8f, yaw += u(g) * 0.05f;
            const glm::vec3 ahead(std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch));
            const glm::vec3 right = glm::normalize(glm::cross(ahead, glm::vec3(0, 0, 1))), up = glm::cross(right, ahead);
            const glm::mat4 inv(glm::vec4(right, 0), glm::vec4(up, 0), glm::vec4(-ahead, 0), glm::vec4(eye, 1));
            was.run(inv, eye, tx, ty, sun, res, high, keep);
            fit.fit({{eye.x, eye.y, eye.z}, {right.x, right.y, right.z}, {up.x, up.y, up.z}, {ahead.x, ahead.y, ahead.z}, tx, ty}, {sun.x, sun.y, sun.z},
                    {.texels = res, .far_half = high, .keep = keep});
            CHECK(fit.leaving == was.want);
            for (int k = 0; k < 3; ++k) {
                const look::Cascade& c = fit.at[k];
                CHECK(c.fresh == was.refresh[k] && same(c.texel, was.texel[k]));
                (c.fresh ? drawn : kept)++;
                for (int i = 0; i < 16; ++i) {
                    const float e = i >= 12 ? 2e-4f : 1e-6f;
                    CHECK(near_(c.clip.m[i], glm::value_ptr(was.vp[k])[i], e));
                    CHECK(near_(c.to_map.m[i], glm::value_ptr(was.tex[k])[i], e));
                }
                // the slice's own points are in the map, and what is near them casts in it
                const float far_d = look::kCascadeSplits[k];
                const glm::vec3 p = eye + ahead * far_d + right * (far_d * tx) + up * (far_d * ty);
                const glm::vec4 q = glm::make_mat4(c.to_map.m) * glm::vec4(p, 1);
                CHECK(q.x > look::kCascadeMargin && q.x < 1 - look::kCascadeMargin && q.y > look::kCascadeMargin && q.y < 1 - look::kCascadeMargin && q.z > 0 && q.z < 1);
                const glm::vec3 above = p + sun * 300.0f;
                CHECK(fit.casts(k, {{above.x, above.y, above.z}, 1.0f}));
                CHECK(!fit.casts(k, {{p.x + 5000, p.y, p.z}, 1.0f}));
            }
        }
    }
    std::printf("cascades: %d boxes kept, %d new\n", kept, drawn);
    CHECK(kept > 1000 && drawn > 1000);
}

static void test_rays(std::mt19937& g) {
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    struct RaysStep {
        int div, taps;
        float gain, cap;
    };
    constexpr RaysStep kRaysSteps[3] = {{8, 24, 3.5f, 0.28f}, {4, 40, 5.0f, 0.36f}, {3, 56, 7.0f, 0.45f}};
    int shown = 0;
    for (int n = 0; n < 6000; ++n) {
        const glm::vec4 c(u(g) * 3, u(g) * 3, 0, u(g) + 0.7f);
        const glm::vec3 key = n % 9 == 0 ? glm::vec3(0) : glm::vec3(std::fabs(u(g)), std::fabs(u(g)), std::fabs(u(g)));
        const float sun_k = std::fabs(u(g)) * 1.2f, strength = std::fabs(u(g)) * 2, gain_env = 1.0f;
        const int level = 1 + static_cast<int>(g() % 3), w = 640 + static_cast<int>(g() % 4000), h = 448 + static_cast<int>(g() % 2000);
        look::RaysPass p;
        const bool on = look::rays_pass({.level = level, .clip = {c.x, c.y, c.z, c.w}, .key = {key.x, key.y, key.z}, .weight = sun_k, .strength = strength, .gain = 1, .w = w, .h = h}, p);
        // (sun_rays_pass)
        bool want = c.w > 0.0f;
        const glm::vec2 su = glm::vec2(c.x, c.y) / c.w * 0.5f + 0.5f;
        const float out = std::max({-su.x, su.x - 1.0f, -su.y, su.y - 1.0f, 0.0f});
        const float fade = std::clamp(1.0f - out / 0.6f, 0.0f, 1.0f);
        want = want && fade > 0.0f;
        CHECK(on == want);
        if (!on || !want) continue;
        ++shown;
        const RaysStep& step = kRaysSteps[level - 1];
        CHECK(p.w == std::max(1, w / step.div) && p.h == std::max(1, h / step.div) && p.taps == step.taps);
        CHECK(same(p.sun[0], su.x) && same(p.sun[1], su.y));
        const float tmax = std::max({key.x, key.y, key.z, 1e-3f});
        const glm::vec3 tint = key.x + key.y + key.z > 0.0f ? key / tmax : glm::vec3(1.0f, 0.95f, 0.85f);
        CHECK(same(p.tint[0], tint.x) && same(p.tint[1], tint.y) && same(p.tint[2], tint.z));
        CHECK(same(p.aspect, static_cast<float>(w) / static_cast<float>(std::max(h, 1))));
        CHECK(same(p.blur[1], step.taps == 40 ? 0.945f : static_cast<float>(std::pow(0.945, 40.0 / step.taps))) && same(p.blur[2], 1.0f / static_cast<float>(step.taps) * 4.0f));
        CHECK(same(p.add, step.gain * gain_env * strength * fade * std::min(sun_k, 1.0f)));
        CHECK(same(p.cap, step.cap * strength * std::max(fade * std::min(sun_k, 1.0f), 1e-3f)));
    }
    CHECK(shown > 2000);
}

int main() {
    std::mt19937 g(7);
    test_sun(g);
    test_ease(g);
    test_cascades(g);
    test_rays(g);
    std::printf("look: %d checks, %d wrong\n", g_checks, g_bad);
    return g_bad != 0;
}
