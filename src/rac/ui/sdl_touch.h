#pragma once
// Optional SDL host adapter. The game polls once per frame, but a touch
// converted to a mouse click may already be up by the end of SDL_PollEvent.
#include <SDL3/SDL.h>

namespace rac::ui {
class SdlTouch {
    bool pressed_ = false;
    float x_ = 0, y_ = 0;
public:
    void begin_frame() { pressed_ = false; }
    void event(const SDL_Event& e) {
        if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST || e.type == SDL_EVENT_FINGER_CANCELED) pressed_ = false;
        if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.which == SDL_TOUCH_MOUSEID &&
            e.button.button == SDL_BUTTON_LEFT) {
            pressed_ = true;
            x_ = e.button.x;
            y_ = e.button.y;
        }
    }
    SDL_MouseButtonFlags sample(SDL_MouseButtonFlags buttons, float& x, float& y) const {
        if (pressed_ && !(buttons & SDL_BUTTON_LMASK)) {
            x = x_;
            y = y_;
            buttons |= SDL_BUTTON_LMASK;
        }
        return buttons;
    }
};
}  // namespace rac::ui
