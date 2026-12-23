#include <rac/ui/pointer.h>

#include <algorithm>
#include <cmath>

namespace rac::ui {

bool to_canvas(const Mapping& m, double wx, double wy, float& x, float& y) {
    if (!(m.view.w > 0.0f) || !(m.view.h > 0.0f) || !(m.xscale > 0.0f) || !(m.canvas_w > 0.0f) || !(m.canvas_h > 0.0f)) return false;
    const double u = (wx - m.view.x) / m.view.w, v = (wy - m.view.y) / m.view.h;
    x = static_cast<float>(((u - 0.5) / m.xscale + 0.5) * m.canvas_w);
    y = static_cast<float>(v * m.canvas_h);
    return true;
}

void Pointer::set_mapping(const Mapping& m) {
    std::lock_guard<std::mutex> hold(lock_);
    map_ = m;
}

void Pointer::set_enabled(bool on) {
    std::lock_guard<std::mutex> hold(lock_);
    if (on == enabled_) return;
    enabled_ = on;
    active_ = awake_ = used_ = known_ = false;
    left_armed_ = right_armed_ = false;
    wheel_ = 0.0;
    next_ = {};
}

void Pointer::set_active(bool on) {
    std::lock_guard<std::mutex> hold(lock_);
    on = on && enabled_;
    if (on == active_) return;
    active_ = on;
    awake_ = false;
    known_ = false;
    left_armed_ = right_armed_ = false;
    wheel_ = 0.0;
    next_ = {};
    if (on) used_ = false;
}

void Pointer::sample(double wx, double wy, bool left, bool right, bool inside) {
    std::lock_guard<std::mutex> hold(lock_);
    const bool left_was = left_, right_was = right_;
    left_ = left;
    right_ = right;
    if (!active_) return;
    if (!inside) {
        left_armed_ = right_armed_ = false;
        next_.left_down = false;
        known_ = false;
        return;
    }
    if (!known_) {  // (just opened, or back in the window: where it rests is not a movement)
        known_ = true;
        rest_x_ = wx;
        rest_y_ = wy;
        wx_ = wx;
        wy_ = wy;
    }
    const bool pressed = (left && !left_was) || (right && !right_was);
    if (!awake_ && (pressed || std::hypot(wx - rest_x_, wy - rest_y_) >= kWakePixels)) {
        awake_ = true;
        next_.moved = true;
    }
    if (awake_ && (wx != wx_ || wy != wy_)) next_.moved = true;
    wx_ = wx;
    wy_ = wy;
    if (!awake_) {
        return;
    }
    float x = 0.0f, y = 0.0f;
    if (!to_canvas(map_, wx, wy, x, y)) return;
    next_.x = x;
    next_.y = y;
    if (left && !left_was) {
        left_armed_ = true;
        used_ = true;
        next_.left_pressed = true;
        next_.press_x = x;
        next_.press_y = y;
    }
    if (!left && left_was && left_armed_) {
        left_armed_ = false;
        next_.left_released = true;
    }
    next_.left_down = left && left_armed_;
    if (right && !right_was) {
        right_armed_ = true;
        used_ = true;
    }
    if (!right && right_was && right_armed_) {
        right_armed_ = false;
        next_.right_clicked = true;
    }
}

void Pointer::wheel(double dy) {
    std::lock_guard<std::mutex> hold(lock_);
    if (!active_) return;
    if (dy * wheel_ > 0.0) wheel_ = 0.0;  // (turned the other way: the notches still kept are dropped. wheel_: positive down the list, dy up)
    wheel_ = std::clamp(wheel_ - dy, -static_cast<double>(kWheelKept), static_cast<double>(kWheelKept));
}

void Pointer::other_input() {
    std::lock_guard<std::mutex> hold(lock_);
    if (!awake_) return;
    awake_ = false;
    rest_x_ = wx_;
    rest_y_ = wy_;
    left_armed_ = right_armed_ = false;
    wheel_ = 0.0;
    next_ = {};
}

bool Pointer::enabled() const {
    std::lock_guard<std::mutex> hold(lock_);
    return enabled_;
}
bool Pointer::active() const {
    std::lock_guard<std::mutex> hold(lock_);
    return active_;
}
bool Pointer::cursor_shown() const {
    std::lock_guard<std::mutex> hold(lock_);
    return active_ && awake_;
}
bool Pointer::used() const {
    std::lock_guard<std::mutex> hold(lock_);
    return used_;
}

PointerFrame Pointer::take() {
    std::lock_guard<std::mutex> hold(lock_);
    PointerFrame f = next_;
    f.awake = active_ && awake_;
    // (the wheel turns a list without waking the pointer: the selection is not where the mouse rests)
    if (active_ && std::fabs(wheel_) >= 1.0) {
        f.wheel = wheel_ > 0.0 ? 1 : -1;
        wheel_ -= f.wheel;
    }
    next_.moved = next_.left_pressed = next_.left_released = next_.right_clicked = false;
    return f;
}

}  // namespace rac::ui
