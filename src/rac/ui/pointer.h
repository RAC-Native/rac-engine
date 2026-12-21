#pragma once
// rac/ui/pointer.h — the mouse as a pointer over a game's menu. Host code, not a port: the PS2 had no mouse.
//
// Two threads: the host's (the window's events, the cursor's mode) writes samples, the game's takes them once a game frame.
// A click shorter than a game frame is not lost, one held over several is one click.
//
// The pointer is asleep until the mouse really moves (kWakePixels) or is clicked, and goes back to sleep at the first press
// on a pad or the keyboard (other_input): asleep it selects nothing and its cursor is hidden, so a mouse left on the table
// never fights the pad.
#include <mutex>

namespace rac::ui {

struct Rect {
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    bool contains(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

// Where the menu's canvas (the coordinates its items are in: 512 x 416 for a PS2 frame) lies in the window.
// `view`: the part of the window the frame fills (bars left out), in the units the cursor's position comes in (GLFW's
// window coordinates, not the framebuffer's pixels: a HiDPI screen's differ).
// `xscale`: how much of the view's width the canvas takes, about its middle (a 4:3 menu in a wide window: below 1).
struct Mapping {
    Rect view;
    float canvas_w = 512.0f, canvas_h = 416.0f;
    float xscale = 1.0f;
};
// False with no canvas. A point outside the canvas still gives its coordinates (a slider dragged past its end).
bool to_canvas(const Mapping& m, double wx, double wy, float& x, float& y);

// One game frame's pointer.
struct PointerFrame {
    bool awake = false;  // (asleep: nothing below counts)
    bool moved = false;
    float x = 0.0f, y = 0.0f;  // on the canvas
    bool left_pressed = false, left_released = false, left_down = false;
    float press_x = 0.0f, press_y = 0.0f;  // where the left button went down (the last time)
    bool right_clicked = false;            // pressed and let go
    int wheel = 0;                         // one notch at most a frame, the others kept: -1 up, 1 down
};

class Pointer {
public:
    static constexpr float kWakePixels = 3.0f;
    static constexpr int kWheelKept = 6;

    // --- the host's thread ---
    void set_mapping(const Mapping& m);
    // A menu the pointer works in is open. Opened: asleep, and a button already held is not a click until pressed again.
    void set_active(bool on);
    // The player's option, Mouse in Menus (each game's row; Bindings::menu_mouse, On by default). Off, no menu is the
    // pointer's: active() stays false whatever set_active says, so a host that asks it leaves the mouse and its bindings to the
    // game, as before rac::ui. Every host frame, before set_active: it may change with the menu open.
    void set_enabled(bool on);
    bool enabled() const;
    // Once a host frame: the cursor's position in the window, the buttons held. `inside` false: the cursor is elsewhere or the
    // window has no focus (nothing is pressed there; a button held is let go without a click).
    void sample(double wx, double wy, bool left, bool right, bool inside);
    void wheel(double dy);  // (the window library's: positive away from the player. Fractions add up: touchpads)
    void other_input();     // a pad's or the keyboard's press
    bool active() const;
    bool cursor_shown() const;  // awake in a menu
    bool used() const;          // clicked in the menu open now, or in the last one

    // --- the game's thread ---
    PointerFrame take();

private:
    mutable std::mutex lock_;
    Mapping map_;
    bool enabled_ = true, active_ = false, awake_ = false, used_ = false, known_ = false;
    double wx_ = 0.0, wy_ = 0.0, rest_x_ = 0.0, rest_y_ = 0.0;
    bool left_ = false, right_ = false, left_armed_ = false, right_armed_ = false;
    double wheel_ = 0.0;
    PointerFrame next_;
};

}  // namespace rac::ui
