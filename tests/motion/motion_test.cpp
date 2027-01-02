#include <cstdio>
#include <cstdlib>
#include <glm/gtc/matrix_transform.hpp>
#include <rac/motion/check.h>
#include <rac/motion/poses.h>
#include <rac/motion/timing.h>

// The EE memory library's boot hook. Synthetic snapshots need no disc.
namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return {}; }
}

using namespace rac::motion;

static void expect(bool ok, int line) {
    if (ok) return;
    std::fprintf(stderr, "motion test failed at line %d\n", line);
    std::exit(1);
}
#define CHECK(test) expect((test), __LINE__)

static void timing() {
    for (int hz : {60, 75, 90, 120, 144, 165, 240, 360, 480}) {
        CHECK(picture_rate(0, hz, false) == hz);
        CHECK(picture_rate(480, hz, true) == hz);
        for (int spacing : spacings(hz)) {
            Cadence cadence;
            int64_t next = 0;
            // An hour, including non-integral ratios at lower rungs.
            for (int64_t n = 0; n < 3600 * 60; ++n) {
                auto p = cadence.step(hz, spacing);
                CHECK(p.count > 0 && p.first >= 0 && p.next_first() < spacing);
                for (int j = 0; j < p.count; ++j) {
                    CHECK(n * hz + p.at(j) == next);
                    CHECK(p.fraction(j) >= 0 && p.fraction(j) < 1);
                    next += spacing;
                }
            }
            CHECK(next == ((3600LL * 60 * hz + spacing - 1) / spacing) * spacing);
        }
        Controller controller;
        int spacing = 0;
        for (int n = 0; n < 201; ++n) spacing = controller.choose(hz, false);
        CHECK(spacing == 60);
        for (size_t i = 1; i < spacings(hz).size(); ++i) {
            for (int n = 0; n < 6; ++n) spacing = controller.choose(hz, true);
            CHECK(spacing == spacings(hz)[i]);
        }
        CHECK(spacing == hz);
        for (int n = 0; n < 800; ++n) spacing = controller.choose(hz, false);
        CHECK(spacing == 60);
    }
    Cost cost;
    cost.add(1);
    cost.add(100);
    CHECK(cost.hi() < 2);
    for (int i = 0; i < 16; ++i) cost.tick();
    CHECK(!cost.any);
}

static void camera() {
    const Limits limits{4, 12, 75, 4, 1, 15};
    Camera c(limits);
    glm::dmat4 out;
    auto view = [](float x, float degrees = 0) {
        return glm::inverse(glm::rotate(glm::translate(glm::mat4(1), glm::vec3(x, 0, 0)), glm::radians(degrees), glm::vec3(0, 0, 1)));
    };
    c.note(1, view(0));
    CHECK(c.carry(1, .5, out) == kExtrapNoHistory);
    c.note(6, view(0));
    CHECK(c.carry(6, .5, out) == kExtrapGap);
    c.note(7, view(13));
    CHECK(c.carry(7, .5, out) == kExtrapMove);
    c.note(7, view(0, 76));
    CHECK(c.carry(7, .5, out) == kExtrapTurn);
    c.note(7, view(.25f));
    CHECK(c.carry(7, .5, out) == kExtrapOk && out[3].x == .375);
    c.note(8, view(3));
    CHECK(c.carry(8, .5, out) == kExtrapMove);
    c.note(8, view(.25f, 16));
    CHECK(c.carry(8, .5, out) == kExtrapTurn);
    CHECK(c.recorded(8, .5, nullptr, 1, 15, out) == kExtrapOk);
    const glm::dmat4 base(1);
    CHECK(!affine(base, glm::inverse(glm::dmat4(view(9))), 1, .5, 8, 90, out) && out[3].x == 9);
    CHECK(!affine(base, glm::dmat4(view(0, 100)), 1, .5, 8, 90, out));
    CHECK(!affine(base, glm::dmat4(0), 1, .5, 8, 90, out));
    CHECK(affine(base, glm::dmat4(view(0, -60)), 2, 1, 8, 90, out));
    CHECK(std::abs(out[0].x) < 1e-6 && std::abs(out[0].y - 1) < 1e-6);
}

static void bodies() {
    using Matrix = Poses::Matrix;
    Objects<Matrix> objects;
    std::vector<Body> list(3);
    std::vector<Matrix> joints(1);
    for (auto& b : list) b.key = b.id = 1 + (&b - list.data());
    list[0].owner = 2;
    list[0].known = true;
    list[0].tip = 0;
    list[1].joint_count = list[1].pose = 1;
    auto& j = joints[0];
    j.r[0].x = j.r[1].y = j.r[2].z = j.r[3].w = 1;
    objects.note(1, true, list, joints);
    list[1].W[3].x = 2;
    list[1].clock = 1;
    list[2].key = 42; // id reused
    objects.note(2, true, list, joints);
    auto run = [&] {
        return objects.carry(
            list, 2, .5, joints, nullptr, 4, 8, 90, true, [](uint32_t) -> const glm::vec3* { return nullptr; },
            [](uint32_t, uint32_t, bool stopped, float f, Matrix* m) {
                CHECK(!stopped);
                m->r[3].y = f == 1 ? 1.f : .49f;
                return "key";
            });
    };
    auto d = run();
    CHECK(d.size() == 2 && d.at(2)[3].x == 1 && d.at(1)[3].y == .5);
    list[1].owner = 1;
    CHECK(run().empty());
}

static void snapshot() {
    RAC_PS2_NS::ps2fpu::enter_ee_rounding();
    static uint8_t bytes[208]{};
    auto put = [](int offset, auto v) { std::memcpy(bytes + offset, &v, sizeof v); };
    put(16, 1u);
    put(24, 64u);
    put(28, 80u);
    for (int k = 0; k < 4; ++k) put(80 + k * 20, 1.f);
    for (int d : {32, 48}) {
        put(d, d == 32 ? 144u : 160u);
        put(d + 4, 1u);
        put(d + 8, 8u);
        put(d + 12, 8u);
    }
    put(150, int16_t(32767));
    put(164, int16_t(32767));
    Poses poses;
    PoseInput in;
    in.rate = .5f;
    in.speed = 1;
    poses.reset();
    auto read = [](uint32_t a, uint32_t n) -> const void* { return a < sizeof bytes && n <= sizeof bytes - a ? bytes + a : nullptr; };
    CHECK(!poses.take(in, bytes, 2, nullptr, read));
    const auto index = poses.take(in, bytes, 1, nullptr, read);
    CHECK(index == 1);
    std::memset(bytes, 0, sizeof bytes);
    Poses::Matrix out, first;
    int count;
    poses.carry(index, 0, false, .5f, &first, count);
    CHECK(count == 1 && first.r[0].x > .7f && first.r[0].x < .9f);
    poses.carry(index, 0, false, 1, &out, count);
    CHECK(count == 1 && std::abs(out.r[0].x) < .001f);
    poses.carry(index, 0, false, .5f, &out, count);
    CHECK(!std::memcmp(&out, &first, sizeof out));
}

int main() {
    timing();
    camera();
    bodies();
    snapshot();
}
