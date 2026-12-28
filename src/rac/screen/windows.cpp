// rac::screen's Windows (windows.h)
#include "windows.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace rac::screen {

namespace {
constexpr float kGrip = 9, kCross = 8, kSnap = 10;  // canvas units: a corner's and a cross's half side; how near an edge pulls
}

void Windows::screen(float width, float height, float margin) {
    if (!(width > 0) || !(height > 0)) return;
    width_ = width, height_ = height, margin_ = margin;
    for (Window& w : windows_) lay(w);
}

// from its place to the canvas
void Windows::lay(Window& w) const {
    const float room_x = std::max(width_ - 2 * margin_, 1.0f), room_y = std::max(height_ - 2 * margin_, 1.0f);
    w.h = std::min({w.tall * height_, room_y, room_x / w.aspect});
    w.w = w.h * w.aspect;
    w.x = margin_ + w.across * (room_x - w.w);
    w.y = margin_ + w.down * (room_y - w.h);
}

// its place from a point of the canvas
void Windows::put(Window& w, float x, float y) const {
    const float free_x = width_ - 2 * margin_ - w.w, free_y = height_ - 2 * margin_ - w.h;
    const auto part_of = [](float v, float free) {
        if (free <= 1) return 0.0f;
        if (v < kSnap) return 0.0f;
        if (v > free - kSnap) return 1.0f;
        return v / free;
    };
    w.across = part_of(x - margin_, free_x);
    w.down = part_of(y - margin_, free_y);
    lay(w);
}

void Windows::keep(const Window& w) {
    if (w.turn < kTurns) places_[w.turn] = {w.across, w.down, w.tall, true};
}

Window* Windows::at(uint8_t id) {
    for (Window& w : windows_)
        if (w.id == id) return &w;
    return nullptr;
}
const Window* Windows::find(uint8_t id) const { return const_cast<Windows*>(this)->at(id); }

bool Windows::open(uint8_t id) {
    const auto it = std::find_if(windows_.begin(), windows_.end(), [&](const Window& w) { return w.id == id; });
    if (it != windows_.end()) {
        std::rotate(it, it + 1, windows_.end());
        return false;
    }
    Window w;
    w.id = id;
    while (std::any_of(windows_.begin(), windows_.end(), [&](const Window& o) { return o.turn == w.turn; })) ++w.turn;
    // the upper right first: the games' own numbers are on the left and at the bottom
    static constexpr float kCorners[kTurns][2] = {{1, 0}, {1, 1}, {0, 1}, {0, 0}};
    const Place& p = places_[w.turn % kTurns];
    w.across = p.known ? p.across : kCorners[w.turn % kTurns][0];
    w.down = p.known ? p.down : kCorners[w.turn % kTurns][1];
    if (p.known) w.tall = p.tall;
    lay(w);
    windows_.push_back(w);
    return true;
}

void Windows::close(uint8_t id) {
    if (held_ != Part::kNone && held_id_ == id) held_ = Part::kNone;
    windows_.erase(std::remove_if(windows_.begin(), windows_.end(), [&](const Window& w) { return w.id == id; }), windows_.end());
}

void Windows::close_all() {
    held_ = Part::kNone;
    windows_.clear();
}

void Windows::shape(uint8_t id, float aspect) {
    Window* w = at(id);
    if (w == nullptr || !(aspect >= 0.25f) || !(aspect <= 8) || aspect == w->aspect) return;
    w->aspect = aspect;
    lay(*w);
}

void Windows::corner(const Window& w, float& x, float& y) const {
    x = w.x + w.w / 2 > width_ / 2 ? w.x : w.x + w.w;
    y = w.y + w.h / 2 > height_ / 2 ? w.y : w.y + w.h;
}

void Windows::cross(const Window& w, float& x, float& y) const {
    // the upper corner on the side of the screen's edge: never where the sizing corner is
    x = w.x + w.w / 2 > width_ / 2 ? w.x + w.w - kCross - 2 : w.x + kCross + 2;
    y = w.y + kCross + 2;
}

Windows::Part Windows::part(const Window& w, float x, float y) const {
    float cx = 0, cy = 0;
    corner(w, cx, cy);
    if (std::abs(x - cx) <= kGrip && std::abs(y - cy) <= kGrip) return Part::kCorner;
    if (x < w.x || y < w.y || x >= w.x + w.w || y >= w.y + w.h) return Part::kNone;
    cross(w, cx, cy);
    return std::abs(x - cx) <= kCross && std::abs(y - cy) <= kCross ? Part::kClose : Part::kBody;
}

Windows::Part Windows::over(uint8_t id) const {
    if (held_ != Part::kNone) return held_id_ == id ? held_ : Part::kNone;
    for (auto w = windows_.rbegin(); w != windows_.rend(); ++w) {
        const Part p = part(*w, mouse_x_, mouse_y_);
        if (p != Part::kNone) return w->id == id ? p : Part::kNone;
    }
    return Part::kNone;
}

bool Windows::mouse(float x, float y, bool down) {
    const bool pressed = down && !was_down_;
    was_down_ = down;
    mouse_x_ = x, mouse_y_ = y;
    if (!down) {
        const bool held = held_ != Part::kNone;
        held_ = Part::kNone;
        if (held) return true;
    }
    if (held_ != Part::kNone) {
        Window* w = at(held_id_);
        if (w == nullptr) {
            held_ = Part::kNone;
            return true;
        }
        if (held_ == Part::kBody) {
            put(*w, x - grip_x_, y - grip_y_);
        } else {
            // the corner opposite stays; the larger of what the two ways ask
            const float far_x = grip_x_, far_y = grip_y_;
            const float h = std::clamp(std::max(std::abs(y - far_y), std::abs(x - far_x) / w->aspect), kSmallest * height_, kLargest * height_);
            const bool left = w->x + w->w / 2 < far_x, up = w->y + w->h / 2 < far_y;
            w->tall = h / height_;
            lay(*w);
            put(*w, left ? far_x - w->w : far_x, up ? far_y - w->h : far_y);
        }
        keep(*w);
        return true;
    }
    for (size_t i = windows_.size(); i-- > 0;) {
        const Part p = part(windows_[i], x, y);
        if (p == Part::kNone) continue;
        if (!pressed) return !down;  // (a press that began elsewhere is not theirs)
        const uint8_t id = windows_[i].id;
        if (p == Part::kClose) {
            close(id);
            closed_.push_back(id);
            return true;
        }
        open(id);  // to the front
        const Window& w = windows_.back();
        held_ = p, held_id_ = id;
        if (p == Part::kBody) {
            grip_x_ = x - w.x, grip_y_ = y - w.y;
        } else {
            float cx = 0, cy = 0;
            corner(w, cx, cy);
            grip_x_ = cx == w.x ? w.x + w.w : w.x;
            grip_y_ = cy == w.y ? w.y + w.h : w.y;
        }
        return true;
    }
    return false;
}

bool Windows::take_closed(uint8_t& id) {
    if (closed_.empty()) return false;
    id = closed_.front();
    closed_.erase(closed_.begin());
    return true;
}

void Windows::move(uint8_t id, float dx, float dy) {
    Window* w = at(id);
    if (w == nullptr) return;
    // (no pull at the edges here: a stick's small steps would never leave them)
    const float free_x = width_ - 2 * margin_ - w->w, free_y = height_ - 2 * margin_ - w->h;
    if (free_x > 1) w->across = std::clamp(w->across + dx / free_x, 0.0f, 1.0f);
    if (free_y > 1) w->down = std::clamp(w->down + dy / free_y, 0.0f, 1.0f);
    lay(*w);
    keep(*w);
}

void Windows::grow(uint8_t id, float dh) {
    Window* w = at(id);
    if (w == nullptr) return;
    w->tall = std::clamp(w->tall + dh / height_, kSmallest, kLargest);
    lay(*w);
    keep(*w);
}

void Windows::next_corner(uint8_t id) {
    Window* w = at(id);
    if (w == nullptr) return;
    // round the screen, from the one it is nearest to
    const bool right = w->across >= 0.5f, low = w->down >= 0.5f;
    w->across = low ? 0.0f : 1.0f;
    w->down = right ? 1.0f : 0.0f;
    lay(*w);
    keep(*w);
}

std::string Windows::layout() const {
    std::string s;
    for (int i = 0; i < kTurns; ++i) {
        const Place& p = places_[i];
        if (!p.known) continue;
        char one[64];
        // (whole thousandths: the same text whatever the system's decimal point)
        std::snprintf(one, sizeof one, "%s%d:%d:%d:%d", s.empty() ? "" : ",", i, static_cast<int>(std::lround(p.across * 1000)),
                      static_cast<int>(std::lround(p.down * 1000)), static_cast<int>(std::lround(p.tall * 1000)));
        s += one;
    }
    return s;
}

void Windows::set_layout(std::string_view s) {
    while (!s.empty()) {
        const std::string one(s.substr(0, s.find(',')));
        s.remove_prefix(std::min(one.size() + 1, s.size()));
        int turn = 0, across = 0, down = 0, tall = 0;
        if (std::sscanf(one.c_str(), "%d:%d:%d:%d", &turn, &across, &down, &tall) != 4 || turn < 0 || turn >= kTurns) continue;
        const auto part_of = [](int v) { return static_cast<float>(std::clamp(v, 0, 1000)) / 1000; };
        places_[turn] = {part_of(across), part_of(down), std::clamp(part_of(tall), kSmallest, kLargest), true};
    }
}

}  // namespace rac::screen
