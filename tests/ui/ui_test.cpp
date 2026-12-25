// rac::ui: the mapping, the pointer's samples, the menu's answers and the cursor's picture.
#include <rac/ui/cursor.h>
#include <rac/ui/focus.h>
#include <rac/ui/menu.h>
#include <rac/ui/sections.h>
#include <rac/ui/pointer.h>

#include <cmath>

#include "check.h"

using namespace rac::ui;

namespace {
bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

Mapping whole(float w, float h) {
    Mapping m;
    m.view = {0.0f, 0.0f, w, h};
    return m;
}
Item choice(uint32_t owner, int index, Rect box) {
    Item i;
    i.owner = owner;
    i.index = index;
    i.box = box;
    return i;
}

void sections() {
    Section grid{7, "tools", 3, 10, 20, 40, 30, .75f,
                 {{1, true, true}, {}, {2, true, false}, {}, {3, true, true}}};
    const Cursor first{7, 0, 0}, last{7, 0, 2}, lower{7, 1, 1};
    CHECK(grid.rows() == 2 && !grid.find({7, 1, 2}) && !grid.find({8, 0, 0}));
    CHECK(grid.step(first, 1, 0) == last && grid.step(first, -1, 0) == last);
    CHECK(grid.step(first, 0, 1) == first && grid.enter(1, 3, first) == lower);
    CHECK(grid.enter(5, 0, first) == first && !grid.find(last)->available);
    int count = 0;
    grid.each([&](Cursor at, const Cell& cell, Rect box) {
        if (cell.focusable) ++count;
        if (at == lower) CHECK(box.contains(50, 50) && !box.contains(70, 50));
    });
    CHECK(count == 3);
    grid.cells.clear();
    CHECK(grid.rows() == 0 && !grid.find(first) && grid.step(first, 1, 0) == first);
}

void mapping() {
    float x = 0.0f, y = 0.0f;
    CHECK(to_canvas(whole(640, 480), 320, 240, x, y) && near(x, 256) && near(y, 208));
    // a 4:3 menu in a 16:9 window: the canvas is the middle three quarters
    Mapping wide = whole(1920, 1080);
    wide.xscale = (4.0f / 3.0f) / (16.0f / 9.0f);
    CHECK(to_canvas(wide, 240, 0, x, y) && near(x, 0) && near(y, 0));
    CHECK(to_canvas(wide, 1680, 1080, x, y) && near(x, 512) && near(y, 416));
    // an ultrawide one, and bars (the view is a part of the window)
    Mapping ultra = whole(3440, 1440);
    ultra.xscale = (4.0f / 3.0f) / (3440.0f / 1440.0f);
    CHECK(to_canvas(ultra, 1720 - 960, 720, x, y) && near(x, 0) && near(y, 208));
    Mapping bars;
    bars.view = {240, 0, 1440, 1080};
    CHECK(to_canvas(bars, 240, 540, x, y) && near(x, 0) && near(y, 208));
    CHECK(to_canvas(bars, 0, 0, x, y) && x < 0.0f);  // (on a bar: outside)
    CHECK(!to_canvas(Mapping{}, 1, 1, x, y));
}

void pointer() {
    Pointer p;
    p.set_mapping(whole(512, 416));
    p.sample(100, 100, true, false, true);  // (the button held as the menu opens)
    p.set_active(true);
    p.sample(100, 100, true, false, true);
    CHECK(!p.take().awake && !p.cursor_shown());
    p.sample(100, 100, false, false, true);
    CHECK(!p.take().left_released);  // (its release is no click)
    p.sample(101, 100, false, false, true);
    CHECK(!p.take().awake);  // (a trembling mouse)
    p.sample(110, 100, false, false, true);
    PointerFrame f = p.take();
    CHECK(f.awake && f.moved && near(f.x, 110) && p.cursor_shown() && !p.used());
    CHECK(!p.take().moved);
    // a click between two game frames
    p.sample(120, 100, true, false, true);
    p.sample(121, 100, false, false, true);
    f = p.take();
    CHECK(f.left_pressed && f.left_released && !f.left_down && near(f.press_x, 120) && p.used());
    f = p.take();
    CHECK(!f.left_pressed && !f.left_released);
    // held outside of the window: no click
    p.sample(121, 100, true, false, true);
    p.take();
    p.sample(-5, 100, true, false, false);
    p.sample(121, 100, false, false, true);
    CHECK(!p.take().left_released);
    // the pad puts it to sleep, a movement wakes it
    p.other_input();
    CHECK(!p.take().awake && !p.cursor_shown());
    p.sample(140, 100, false, false, true);
    CHECK(p.take().awake);
    // the wheel: a notch a frame, fractions, the other way
    p.wheel(-3);
    CHECK(p.take().wheel == 1 && p.take().wheel == 1 && p.take().wheel == 1 && p.take().wheel == 0);
    p.wheel(0.5);
    CHECK(p.take().wheel == 0);
    p.wheel(0.5);
    CHECK(p.take().wheel == -1);
    p.wheel(-4);
    p.take();
    p.wheel(1);
    CHECK(p.take().wheel == -1 && p.take().wheel == 0);
    // the right button
    p.sample(140, 100, false, true, true);
    CHECK(!p.take().right_clicked);
    p.sample(140, 100, false, false, true);
    CHECK(p.take().right_clicked);
    p.set_active(false);
    CHECK(!p.cursor_shown() && p.used());
    p.set_active(true);
    CHECK(!p.used());
    // Mouse in Menus turned off by a click in the open menu: nothing more is the pointer's, nor in the next menu
    p.sample(100, 100, true, false, true);
    p.take();
    p.set_enabled(false);
    p.set_active(true);
    CHECK(!p.enabled() && !p.active() && !p.cursor_shown() && !p.used());
    p.sample(100, 100, false, false, true);
    p.sample(200, 100, true, true, true);
    p.sample(200, 100, false, false, true);
    p.wheel(-2);
    f = p.take();
    CHECK(!f.awake && !f.moved && !f.left_pressed && !f.left_released && !f.right_clicked && f.wheel == 0);
    // on again by the pad, the menu still open: asleep until the mouse moves
    p.set_enabled(true);
    p.set_active(true);
    p.sample(200, 100, false, false, true);
    CHECK(p.active() && !p.take().awake);
    p.sample(220, 100, false, false, true);
    CHECK(p.take().awake && p.cursor_shown());
}

PointerFrame at(float x, float y) {
    PointerFrame f;
    f.awake = f.moved = true;
    f.x = x;
    f.y = y;
    return f;
}
PointerFrame press(float x, float y) {
    PointerFrame f = at(x, y);
    f.left_pressed = f.left_down = true;
    f.press_x = x;
    f.press_y = y;
    return f;
}
PointerFrame release(float x, float y) {
    PointerFrame f = at(x, y);
    f.left_released = true;
    return f;
}

void menu() {
    Menu m;
    const auto fill = [&m] {
        m.clear();
        for (int i = 0; i < 3; ++i) m.add(choice(7, i, {10, 10.0f + 20.0f * static_cast<float>(i), 100, 20}));
        m.add(choice(8, 0, {200, 10, 50, 50}));
        Item yes = choice(9, 0, {300, 10, 50, 20});
        yes.kind = Item::Kind::kButton;
        yes.action = 0x20;
        m.add(yes);
        Item bar = choice(7, 3, {10, 80, 200, 20});
        bar.kind = Item::Kind::kSlider;
        bar.track = {110, 80, 100, 20};
        m.add(bar);
    };
    fill();
    CHECK(m.any(8) && !m.any(5) && m.items().size() == 6);
    // hover chooses, once
    Step s = m.step(at(20, 35), {7, 0});
    CHECK(s.choose && s.item.index == 1 && !s.confirm && m.over_item());
    s = m.step(at(20, 35), {7, 1});
    CHECK(!s.choose);
    // resting on an item does not take the pad's choice back
    PointerFrame still = at(20, 35);
    still.moved = false;
    CHECK(!m.step(still, {7, 0}).choose);
    // a click: at the release, on the item it began on
    s = m.step(press(20, 35), {7, 1});
    CHECK(!s.confirm);
    s = m.step(release(20, 35), {7, 1});
    CHECK(s.confirm && s.item.index == 1 && s.item.action == 0);
    m.step(press(20, 35), {7, 1});
    CHECK(!m.step(release(20, 55), {7, 1}).confirm);
    CHECK(!m.step(release(20, 35), {7, 1}).confirm);  // (no press)
    // on another list: chosen, confirmed when the game's focus is there
    s = m.step(press(210, 20), {7, 1});
    CHECK(s.choose && s.item.owner == 8);
    s = m.step(release(210, 20), {7, 1});
    CHECK(s.choose && !s.confirm);
    s = m.step(still, {8, 0});
    CHECK(s.confirm && s.item.owner == 8 && !s.choose);
    CHECK(!m.step(still, {8, 0}).confirm);
    // never there: dropped
    m.step(press(210, 20), {7, 1});
    m.step(release(210, 20), {7, 1});
    for (int i = 0; i < Menu::kConfirmWait; ++i) CHECK(!m.step(still, {7, 1}).confirm);
    CHECK(!m.step(still, {8, 0}).confirm);
    // a button: its action, nothing chosen
    s = m.step(at(310, 15), {7, 1});
    CHECK(!s.choose && m.over_item());
    m.step(press(310, 15), {7, 1});
    s = m.step(release(310, 15), {7, 1});
    CHECK(s.confirm && s.item.action == 0x20);
    // a slider follows past its end and does not confirm; its name is an ordinary choice
    s = m.step(press(160, 90), {7, 3});
    CHECK(s.drag && near(s.level, 0.5f) && s.item.index == 3);
    PointerFrame held = at(500, 300);
    held.left_down = true;
    s = m.step(held, {7, 3});
    CHECK(s.drag && near(s.level, 1.0f));
    s = m.step(release(160, 90), {7, 3});
    CHECK(!s.drag && !s.confirm);
    m.step(press(20, 90), {7, 3});
    CHECK(m.step(release(20, 90), {7, 3}).confirm);
    // back, the wheel, a click on nothing
    PointerFrame b = at(400, 400);
    b.right_clicked = true;
    CHECK(m.step(b, {7, 1}).back);
    PointerFrame w;
    w.wheel = -1;
    CHECK(m.step(w, {7, 1}).scroll == -1);  // (asleep: it still turns the list)
    m.step(press(400, 400), {7, 1});
    CHECK(!m.step(release(400, 400), {7, 1}).confirm);
    m.step(press(400, 400), {7, 1}, true);
    CHECK(m.step(release(400, 400), {7, 1}, true).confirm);
    // drawn last, on top
    m.add(choice(10, 4, {0, 0, 512, 416}));
    CHECK(m.at(20, 35)->owner == 10);
}

void cursor() {
    for (int size : {32, 48, 64}) {
        const CursorImage c = cursor_image(size, {{255, 0, 0}, {255, 0, 0}, {0, 255, 0}, {0, 0, 255}});
        CHECK(c.size == size && c.rgba.size() == static_cast<size_t>(size) * static_cast<size_t>(size) * 4);
        const auto px = [&c](int x, int y) { return &c.rgba[(static_cast<size_t>(y) * static_cast<size_t>(c.size) + static_cast<size_t>(x)) * 4]; };
        CHECK(px(c.hot_x, c.hot_y)[3] > 0);  // (the tip is on the arrow)
        CHECK(px(size - 1, size - 1)[3] == 0 && px(size - 1, 0)[3] == 0);
        const uint8_t* in = px(size / 4, size / 2);
        CHECK(in[0] == 255 && in[3] == 255);
        for (int k = 0; k < size; ++k) CHECK(px(0, k)[3] == 0);  // (the outline is not cut by the picture's side)
    }
    CHECK(cursor_size(480) == 32 && cursor_size(1080) == 64 && cursor_size(720) == 48 && cursor_size(2160) == 64);
}

void focus() {
    FocusHold h;
    CHECK(!h.step(true, false) && !h.step(true, false));  // (never focused yet: the window not shown, the game runs)
    CHECK(!h.step(true, true));
    CHECK(h.step(true, false) && h.changed() && h.step(true, false) && !h.changed() && h.turns() == 2);
    CHECK(!h.step(true, true) && h.changed() && h.turns() == 2);
    CHECK(!h.step(false, false));  // (the option off)
    CHECK(h.step(true, false) && h.turns() == 1);
}
}  // namespace

int main() {
    sections();
    mapping();
    pointer();
    menu();
    cursor();
    focus();
    return finish("ui");
}
