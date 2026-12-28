#pragma once
// rac/safe_start/ask_glfw.h: how a game on GLFW starts after a run that did not end properly (docs/crash-reports.md, "The next start").
// Include it in one unit, after GLFW/glfw3.h. The question has a window of its own, before the game's: OpenGL 1.1's calls alone (pixels
// put in a window), so it shows whatever renderer the game crashed on. Pad, keyboard and mouse answer it.
#include <rac/crash/crash.h>
#include <rac/platform/platform.h>
#include <rac/safe_start/start.h>

#if defined(_WIN32)
#define RAC_SAFE_START_GL __stdcall
#else
#define RAC_SAFE_START_GL
#endif

namespace rac::safe_start {

namespace detail {

struct Asked {
    Question* question;
    bool chosen = false;
};

// What the pads hold now, all of them: up (-1) or down (1), and the button that chooses. A pad without a mapping: its hat, its first stick, any button
inline void pads_held(int& way, bool& choose) {
    way = 0, choose = false;
    const auto hold = [&](bool up, bool down) { way = up == down ? way : up ? -1 : 1; };
    for (int j = 0; j <= GLFW_JOYSTICK_LAST; ++j) {
        if (GLFWgamepadstate s; glfwGetGamepadState(j, &s) == GLFW_TRUE) {
            const float y = s.axes[GLFW_GAMEPAD_AXIS_LEFT_Y];
            hold(s.buttons[GLFW_GAMEPAD_BUTTON_DPAD_UP] != 0 || y < -0.6f, s.buttons[GLFW_GAMEPAD_BUTTON_DPAD_DOWN] != 0 || y > 0.6f);
            choose = choose || s.buttons[GLFW_GAMEPAD_BUTTON_A] != 0 || s.buttons[GLFW_GAMEPAD_BUTTON_START] != 0;
        } else if (glfwJoystickPresent(j)) {
            int hats = 0, axes = 0, buttons = 0;
            const unsigned char* hat = glfwGetJoystickHats(j, &hats);
            const float* axis = glfwGetJoystickAxes(j, &axes);
            const unsigned char* button = glfwGetJoystickButtons(j, &buttons);
            for (int i = 0; i < hats; ++i) hold((hat[i] & GLFW_HAT_UP) != 0, (hat[i] & GLFW_HAT_DOWN) != 0);
            if (axes > 1) hold(axis[1] < -0.6f, axis[1] > 0.6f);
            for (int i = 0; i < buttons - 4 * hats; ++i) choose = choose || button[i] != 0;  // (GLFW lists the hats' directions after the buttons)
        }
    }
}

// False: no window could be made, nothing was asked
inline bool window(Question& q, const char* title, Answer& answer) {
    glfwDefaultWindowHints();
    glfwWindowHint(GLFW_RESIZABLE, GLFW_FALSE);
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    GLFWwindow* w = glfwCreateWindow(Question::kWidth, Question::kHeight, title, nullptr, nullptr);
    glfwDefaultWindowHints();
    if (w == nullptr) return false;
    glfwMakeContextCurrent(w);
    const auto viewport = reinterpret_cast<void(RAC_SAFE_START_GL*)(int, int, int, int)>(glfwGetProcAddress("glViewport"));
    const auto raster = reinterpret_cast<void(RAC_SAFE_START_GL*)(float, float)>(glfwGetProcAddress("glRasterPos2f"));
    const auto zoom = reinterpret_cast<void(RAC_SAFE_START_GL*)(float, float)>(glfwGetProcAddress("glPixelZoom"));
    const auto put = reinterpret_cast<void(RAC_SAFE_START_GL*)(int, int, unsigned, unsigned, const void*)>(glfwGetProcAddress("glDrawPixels"));
    const bool can = viewport != nullptr && raster != nullptr && zoom != nullptr && put != nullptr;
    if (can) {
        glfwSwapInterval(1);
        if (const GLFWvidmode* m = glfwGetPrimaryMonitor() != nullptr ? glfwGetVideoMode(glfwGetPrimaryMonitor()) : nullptr; m != nullptr) {
            int x = 0, y = 0, ww = 0, wh = 0;
            glfwGetMonitorPos(glfwGetPrimaryMonitor(), &x, &y);
            glfwGetWindowSize(w, &ww, &wh);
            glfwSetWindowPos(w, x + (m->width - ww) / 2, y + (m->height - wh) / 2);  // (Wayland: the desktop's choice)
        }
        Asked asked{&q};
        glfwSetWindowUserPointer(w, &asked);
        glfwSetKeyCallback(w, [](GLFWwindow* win, int key, int, int action, int mods) {
            if (action != GLFW_PRESS || (mods & (GLFW_MOD_ALT | GLFW_MOD_CONTROL | GLFW_MOD_SUPER)) != 0) return;
            Asked& a = *static_cast<Asked*>(glfwGetWindowUserPointer(win));
            if (key == GLFW_KEY_UP || key == GLFW_KEY_W) a.question->move(-1);
            if (key == GLFW_KEY_DOWN || key == GLFW_KEY_S) a.question->move(1);
            if (key == GLFW_KEY_TAB) a.question->move(0);
            if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER || key == GLFW_KEY_SPACE) a.chosen = true;
        });
        glfwSetCursorPosCallback(w, [](GLFWwindow* win, double x, double y) {
            int ww = 0, wh = 0;
            glfwGetWindowSize(win, &ww, &wh);
            static_cast<Asked*>(glfwGetWindowUserPointer(win))->question->hover(x, y, ww, wh);
        });
        glfwSetMouseButtonCallback(w, [](GLFWwindow* win, int button, int action, int) {
            double x = 0, y = 0;
            int ww = 0, wh = 0;
            glfwGetCursorPos(win, &x, &y);
            glfwGetWindowSize(win, &ww, &wh);
            Asked& a = *static_cast<Asked*>(glfwGetWindowUserPointer(win));
            if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS && a.question->point(x, y, ww, wh)) a.chosen = true;
        });
        int way = 0;
        bool choose = false;
        pads_held(way, choose);  // (what is held as the window opens is not an answer)
        glfwShowWindow(w);
        glfwFocusWindow(w);
        while (!glfwWindowShouldClose(w) && !asked.chosen) {
            int fw = 0, fh = 0;
            glfwGetFramebufferSize(w, &fw, &fh);
            if (fw > 0 && fh > 0) {
                q.draw(fw, fh);
                viewport(0, 0, fw, fh);
                raster(-1.0f, 1.0f);  // (the top left; the rows go down)
                zoom(1.0f, -1.0f);
                put(fw, fh, 0x1908 /* GL_RGBA */, 0x1401 /* GL_UNSIGNED_BYTE */, q.pixels().data());
                glfwSwapBuffers(w);
            }
            glfwWaitEventsTimeout(1.0 / 60);
            int to = 0;
            bool c = false;
            pads_held(to, c);
            if (to != 0 && to != way) q.move(to);
            if (c && !choose) asked.chosen = true;
            way = to, choose = c;
        }
        answer = asked.chosen ? q.selected() : Answer::kLeft;
    }
    glfwMakeContextCurrent(nullptr);
    glfwDestroyWindow(w);
    return can;
}

}  // namespace detail

// How to start, after glfwInit and before the game's window and its hints (they are put back to the defaults). `last`: crash::last_run()'s.
// `renderer`: safe mode's. `pads`: called before a question, for the game's own pad mappings. kLeft: the question was closed, main returns
inline Answer start(const char* title, const char* renderer, crash::LastRun last, void (*pads)() = nullptr) {
    const First f = first(last);
    if (f != First::kAsk) return f == First::kSafe ? Answer::kSafe : Answer::kNormal;
    if (pads != nullptr) pads();
    Question q(title, platform::system_language(), renderer);
    Answer a = Answer::kNormal;
    crash::asking(true);
    const bool shown = detail::window(q, title, a);
    crash::asking(false);
    return answered(last, shown, a);
}

}  // namespace rac::safe_start
