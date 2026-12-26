// rac/screen/grab_gl.h on a real OpenGL 3.3 context (a hidden window): grab_vk.cpp's test, and the state it must leave as it was.
#include <glad/glad.h>
// (after the loader)
#include <GLFW/glfw3.h>
#include <rac/screen/grab_gl.h>
#include <rac/screen/place_gl.h>

#include <cstdio>
#include <cstdlib>
#include <vector>

int main() {
    if (!glfwInit()) return std::fprintf(stderr, "no display\n"), 77;
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* win = glfwCreateWindow(1920, 1080, "grab", nullptr, nullptr);
    if (win == nullptr) return std::fprintf(stderr, "no OpenGL 3.3\n"), 77;
    glfwMakeContextCurrent(win);
    gladLoadGLLoader(reinterpret_cast<GLADloadproc>(glfwGetProcAddress));
    GLuint fbo = 0, tex = 0;
    glGenFramebuffers(1, &fbo);
    glGenTextures(1, &tex);
    rac::screen::GlGrab grab;
    rac::screen::GlPlace place;
    int failures = 0, given = 0;
    std::vector<int> asked;
    for (const auto& [w, h] : {std::pair{1920, 1080}, {1280, 720}, {3440, 1440}}) {
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        for (int n = 0; n < 24; ++n) {
            const int red = 10 + n * 10;
            glDisable(GL_SCISSOR_TEST);
            glClearColor(0, 0, 1, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            glEnable(GL_SCISSOR_TEST);
            glScissor(0, 0, w / 2, h / 2);
            glClearColor(static_cast<float>(red) / 255, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            if (n % 5 != 4 && grab.take(fbo, 40, 40, w - 80, h - 80, n % 2 ? 960 : 0, n % 2 ? 544 : 0)) asked.push_back(red);
            // the same picture at three quarters, 60 from the left and 100 from the bottom, what is around it green
            const int tw = w * 3 / 4, th = h * 3 / 4;
            if (!place.put(fbo, 0, 0, w, h, 60, 100, tw, th, 0, 1, 0)) ++failures;
            const auto is = [&](int x, int y, int r, int g, int b) {
                uint8_t q[4] = {};
                glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, q);
                if (std::abs(q[0] - r) > 1 || q[1] != g || q[2] != b) std::fprintf(stderr, "placed %d: (%d, %d) is %d %d %d\n", w, x, y, q[0], q[1], q[2]), ++failures;
            };
            is(58, 200, 0, 255, 0), is(200, 98, 0, 255, 0), is(62 + tw, 200, 0, 255, 0), is(200, 102 + th, 0, 255, 0);
            is(62, 102, red, 0, 0), is(62, 98 + th, 0, 0, 255), is(58 + tw, 102, 0, 0, 255), is(58 + tw, 98 + th, 0, 0, 255);
            GLint rd = 0, dr = 0, pk = 0;
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &rd), glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &dr), glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pk);
            if (rd != static_cast<GLint>(fbo) || dr != static_cast<GLint>(fbo) || pk != 0 || !glIsEnabled(GL_SCISSOR_TEST) || glGetError() != GL_NO_ERROR) ++failures;
            glFlush();
            grab.read([&](const uint8_t* px, int gw, int gh, int stride, bool) {
                ++given;
                const int want = asked.front();
                asked.erase(asked.begin());
                const auto at = [&](int x, int y, int k) { return px[static_cast<ptrdiff_t>(y) * stride + x * 4 + k]; };
                const bool ok = (gw == 960 && gh == 544) == ((want - 10) / 10 % 2 != 0) && gh >= 380 && gh < 800 && std::abs(at(4, 4, 0) - want) <= 1 && at(4, 4, 2) == 0 && at(gw - 4, 4, 2) == 255 && at(4, gh - 4, 2) == 255 &&
                                at(gw / 2 - 8, gh / 2 - 8, 2) == 0 && at(gw / 2 + 8, gh / 2 + 8, 0) == 0;
                if (!ok) std::fprintf(stderr, "%dx%d -> %dx%d: red %d, wanted %d\n", w, h, gw, gh, at(4, 4, 0), want), ++failures;
            });
        }
        if (w == 1280) grab.free(), place.free(), asked.clear();
    }
    grab.free(), place.free();
    if (glGetError() != GL_NO_ERROR) ++failures;
    glfwTerminate();
    std::printf("screen_grab gl: %d given, %d failure(s)\n", given, failures);
    return failures != 0 || given < 20;
}
