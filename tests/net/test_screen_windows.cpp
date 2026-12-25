// rac/screen/windows.h: the picture-in-picture windows stay on the screen whatever is done to them, keep their corner when the
// screen changes, answer the mouse (drag, size, close, which is on top) and a pad, and their places survive a settings file.
#include <rac/screen/windows.h>

#include <cmath>
#include <random>

#include "check.h"

using namespace rac::screen;

namespace {

bool inside(const Windows& v, float w, float h) {
    for (const Window& x : v.all())
        if (x.x < 7.9f || x.y < 7.9f || x.x + x.w > w - 7.9f || x.y + x.h > h - 7.9f || std::abs(x.w / x.h - x.aspect) > 0.01f) return false;
    return true;
}

void test_places() {
    Windows v;
    v.screen(796, 448);
    CHECK(v.open(3) && v.open(5) && v.open(7) && !v.open(3));
    CHECK(v.all().back().id == 3);
    CHECK(inside(v, 796, 448));
    const Window a = *v.find(3), b = *v.find(5);
    CHECK(a.x + a.w == 788 && a.y == 8 && b.x + b.w == 788 && b.y + b.h == 440);
    v.screen(1062, 448);  // 21:9: the same corner
    CHECK(std::abs(v.find(3)->x + v.find(3)->w - 1054) < 0.01f);
    v.shape(3, 4.0f / 3);
    CHECK(inside(v, 1062, 448));
    v.close(5);
    CHECK(v.open(9) && v.find(9)->turn == 1);  // the free turn
}

void test_mouse() {
    Windows v;
    v.screen(796, 448);
    v.open(1);
    Window w = *v.find(1);
    CHECK(!v.mouse(100, 300, false));
    CHECK(v.mouse(w.x + 50, w.y + 50, false) && v.over(1) == Windows::Part::kBody);
    CHECK(v.mouse(w.x + 50, w.y + 50, true) && v.holding());
    CHECK(v.mouse(150, 250, true));
    CHECK(std::abs(v.find(1)->x - 100) < 0.01f && std::abs(v.find(1)->y - 200) < 0.01f);
    CHECK(v.mouse(150, 250, false) && !v.holding());
    // its corner: the opposite one stays
    w = *v.find(1);
    float x = 0, y = 0;
    v.corner(w, x, y);
    CHECK(x == w.x + w.w && y == w.y);
    CHECK(v.mouse(x, y, true));
    CHECK(v.mouse(x + 60, y - 30, true));
    v.mouse(x + 60, y - 30, false);
    CHECK(v.find(1)->w > w.w + 50 && std::abs(v.find(1)->x - w.x) < 0.5f && std::abs(v.find(1)->y + v.find(1)->h - w.y - w.h) < 0.5f);
    // near an edge it goes to it
    w = *v.find(1);
    v.mouse(w.x + 40, w.y + 40, true);
    v.mouse(8 + 6 + 40, w.y + 40, true);
    v.mouse(8 + 6 + 40, w.y + 40, false);
    CHECK(v.find(1)->x == 8);
    // a press that began outside is nobody's
    CHECK(!v.mouse(700, 20, true));
    w = *v.find(1);
    CHECK(!v.mouse(w.x + 40, w.y + 40, true) && !v.holding());
    v.mouse(w.x + 40, w.y + 40, false);
    // two on the same spot: the one on top; the cross
    v.open(2);
    v.move(2, w.x - v.find(2)->x, w.y - v.find(2)->y);
    const Window top = *v.find(2);
    CHECK(v.mouse(top.x + top.w / 2, top.y + top.h / 2, false));
    CHECK(v.over(2) == Windows::Part::kBody && v.over(1) == Windows::Part::kNone);
    v.cross(top, x, y);
    CHECK(v.mouse(x, y, false) && v.over(2) == Windows::Part::kClose);
    CHECK(v.mouse(x, y, true) && !v.is_open(2) && v.is_open(1));
    uint8_t id = 0;
    CHECK(v.take_closed(id) && id == 2 && !v.take_closed(id));
}

void test_pad_and_layout() {
    Windows v;
    v.screen(796, 448);
    v.open(1);
    const float h = v.find(1)->h;
    for (int i = 0; i < 500; ++i) v.grow(1, 2);
    CHECK(inside(v, 796, 448) && v.find(1)->h > h * 2);
    for (int i = 0; i < 500; ++i) v.grow(1, -2);
    CHECK(std::abs(v.find(1)->tall - Windows::kSmallest) < 0.001f);
    v.next_corner(1);  // from the upper right, round
    CHECK(v.find(1)->across == 1 && v.find(1)->down == 1);
    v.next_corner(1);
    CHECK(v.find(1)->across == 0 && v.find(1)->down == 1);
    v.next_corner(1);
    CHECK(v.find(1)->across == 0 && v.find(1)->down == 0);
    v.next_corner(1);
    CHECK(v.find(1)->across == 1 && v.find(1)->down == 0);
    v.move(1, -200, 60);
    const std::string s = v.layout();
    Windows u;
    u.screen(796, 448);
    u.set_layout(s);
    u.open(9);
    CHECK(std::abs(u.find(9)->x - v.find(1)->x) < 1 && std::abs(u.find(9)->y - v.find(1)->y) < 1 && u.layout() == s);
    for (const char* bad : {"", ",", "9:1:1:1", "0:99999:-5:99999", "x", "0:1", "1:2:3:4:5:6,,,"}) u.set_layout(bad);
    u.close_all();
    u.open(1), u.open(2);
    CHECK(inside(u, 796, 448));
}

void test_anything() {
    std::mt19937 rng(5);
    Windows v;
    float w = 796, h = 448;
    const auto r = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
    for (int i = 0; i < 200000; ++i) {
        const uint8_t id = static_cast<uint8_t>(rng() % 6);
        switch (rng() % 12) {
            case 0: v.open(id); break;
            case 1: v.close(id); break;
            case 2: w = r(300, 1700), h = 448, v.screen(w, h); break;
            case 3: v.shape(id, r(0.2f, 9)); break;
            case 4: v.move(id, r(-300, 300), r(-300, 300)); break;
            case 5: v.grow(id, r(-200, 200)); break;
            case 6: v.next_corner(id); break;
            default: v.mouse(r(-50, w + 50), r(-50, h + 50), rng() % 3 != 0); break;
        }
        if (i == 0) v.screen(w, h);
        if (!inside(v, w, h)) {
            CHECK(!"a window left the screen");
            return;
        }
    }
}

}  // namespace

int main() {
    test_places();
    test_mouse();
    test_pad_and_layout();
    test_anything();
    return finish("net_screen_windows");
}
