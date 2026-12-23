#include <rac/ui/menu.h>

#include <algorithm>

namespace rac::ui {

void Menu::clear() { items_.clear(); }
void Menu::add(const Item& i) {
    if (i.box.w > 0.0f && i.box.h > 0.0f) items_.push_back(i);
}
bool Menu::any(uint32_t owner) const {
    return std::any_of(items_.begin(), items_.end(), [owner](const Item& i) { return i.owner == owner; });
}
const Item* Menu::at(float x, float y) const {
    for (auto i = items_.rbegin(); i != items_.rend(); ++i)
        if (i->box.contains(x, y)) return &*i;
    return nullptr;
}
void Menu::cancel() {
    press_ = press_free_ = drag_ = false;
    wait_ = 0;
}

Step Menu::step(const PointerFrame& p, Choice chosen, bool free_click) {
    Step s;
    s.scroll = p.wheel;
    if (!p.awake) {
        cancel();
        over_ = false;
        return s;
    }
    const Item* hit = at(p.x, p.y);
    over_ = hit != nullptr;
    const auto is_chosen = [&chosen](const Item& i) { return chosen == Choice{i.owner, i.index}; };
    const auto choose = [&](const Item& i) {
        if (i.kind == Item::Kind::kButton || is_chosen(i)) return;
        s.choose = true;
        s.item = i;
    };
    if (p.right_clicked) {
        cancel();
        s.back = true;
        return s;
    }
    if (p.left_pressed) {
        wait_ = 0;
        const Item* down = at(p.press_x, p.press_y);
        press_ = down != nullptr;
        press_free_ = down == nullptr && free_click;
        drag_ = false;
        if (down != nullptr) {
            pressed_ = *down;
            drag_ = down->kind == Item::Kind::kSlider && down->track.contains(p.press_x, p.press_y);
            choose(*down);
        }
    } else if (p.moved && hit != nullptr && !p.left_down && wait_ == 0) {
        choose(*hit);
    }
    if (drag_ && (p.left_down || p.left_pressed)) {
        s.drag = true;
        s.item = pressed_;
        s.level = std::clamp((p.x - pressed_.track.x) / std::max(pressed_.track.w, 1.0f), 0.0f, 1.0f);
        return s;
    }
    if (p.left_released) {
        if (drag_) {
            // (the level is set: no confirm)
        } else if (press_ && hit != nullptr && same(*hit, pressed_)) {
            pending_ = *hit;
            wait_ = kConfirmWait;
        } else if (press_free_ && hit == nullptr && free_click) {
            s.confirm = true;
            s.item = {};
            s.item.owner = chosen.owner;
            s.item.index = chosen.index;
        }
        press_ = press_free_ = drag_ = false;
    }
    if (wait_ > 0) {
        if (pending_.kind == Item::Kind::kButton || is_chosen(pending_)) {
            wait_ = 0;
            s.choose = false;
            s.confirm = true;
            s.item = pending_;
        } else {
            --wait_;
            s.choose = true;
            s.item = pending_;
        }
    }
    return s;
}

}  // namespace rac::ui
