// rac::fur's grooms on one made up here.
#include <rac/fur/groom.h>
#include <rac/fur/shells.h>

#include <cmath>
#include <cstdio>

namespace {
int g_bad = 0;
void check(bool ok, const char* what) {
    if (!ok) ++g_bad, std::printf("FAILED: %s\n", what);
}
bool near(float a, float b, float e = 1e-3f) { return std::fabs(a - b) <= e; }
}  // namespace

int main() {
    using namespace rac::fur;
    Groom g;
    std::string err;
    check(Groom::parse("mirror y\n# a comment\nbox -100 -100 0 100 100 50\nuv 0 0 0 0.5 0.5\nbare 0 0.4 0.4 0.5 0.5\n"
                       "guide 0 50 10  2 0 0  8\nguide 0 10 10  0 1 0  0  # none\n", g, err), "a groom read");
    check(g.guides().size() == 4 && near(g.max_length(), 8.0f), "the mirrored guides, the longest hair");
    const Vec3 up = {0, 0, 1};
    Hair h = g.at({0, 50, 10}, up, 0, 0.1f, 0.1f);
    check(near(h.length, 8.0f, 0.01f) && near(h.dir[0], 1.0f, 0.01f), "a vertex at a guide has its hair");
    check(near(g.at({0, -50, 10}, up, 0, 0.1f, 0.1f).length, 8.0f, 0.01f), "and on the other side");
    check(near(g.at({0, 10, 10}, up, 0, 0.1f, 0.1f).length, 0.0f, 0.01f), "a guide without hair");
    const float mid = g.at({0, 30, 10}, up, 0, 0.1f, 0.1f).length;
    check(mid > 1.0f && mid < 7.0f, "between two guides, between their lengths");
    check(near(g.at({0, 50, 10}, up, 0, 2.1f, -0.9f).length, 8.0f, 0.01f), "the UV repeats");
    check(g.at({0, 50, 10}, up, 0, 0.7f, 0.1f).length == 0.0f, "outside the texture's part");
    check(g.at({0, 50, 10}, up, 1, 0.1f, 0.1f).length == 0.0f, "another texture");
    check(g.at({0, 50, 10}, up, 0, 0.45f, 0.45f).length == 0.0f, "a bare part");
    check(g.at({0, 50, 60}, up, 0, 0.1f, 0.1f).length == 0.0f, "outside the box");
    h = g.at({0, 50, 10}, {0.6f, 0, 0.8f}, 0, 0.1f, 0.1f);
    check(near(h.dir[0] * 0.6f + h.dir[2] * 0.8f, 0.0f), "the direction lies on the surface");
    check(pack({{1, 0, -1}, 4}, 8) == std::array<std::int8_t, 4>{127, 0, -127, 64}, "packed");
    check(!Groom::parse("mirror y\nguide 1 2 3\n", g, err) && err.rfind("line 2", 0) == 0 && g.empty(), "a short line refused");
    check(!Groom::parse("fringe 1\n", g, err), "an unknown line refused");
    check(shell_count(0.3f, 24) == 0 && shell_count(2, 24) == 4 && shell_count(10, 24) == 13 && shell_count(90, 24) == 24, "the shells by the size on the screen");
    check(length_class(0.05f) == 0 && length_class(0.12f) == 0 && length_class(0.2f) == 1 && length_class(0.5f) == 2 && length_class(1.0f) == 3, "the classes by length");
    check(hair_volume().size() == static_cast<std::size_t>(kVolume) * kVolume * kVolume * 4 && hair_volume() == hair_volume(), "the hairs' volume, the same each time");
    float last = 0.0f;
    bool rising = true;
    int drawn = 0;
    each_shell(10.0f, 24, [&](int, float h, float) {
        rising = rising && h >= last;
        last = h;
        ++drawn;
    });
    check(rising && last == 1.0f && drawn == 13 + 7 + 4 + 4, "the classes' shells by height");
    std::printf(g_bad == 0 ? "fur: ok\n" : "fur: %d failed\n", g_bad);
    return g_bad == 0 ? 0 : 1;
}
