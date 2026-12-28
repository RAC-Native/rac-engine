#pragma once
// rac/screen/place_gl.h - place_vk.h's on OpenGL 3.3. Header-only, over the game's own OpenGL loader: include that before.
//
//   GlPlace place;     place.put(framebuffer, x, y, w, h, to_x, to_y, to_w, to_h);   // on the thread with the context, rows from the bottom
namespace rac::screen {

class GlPlace {
public:
    // the part of a framebuffer (0: the window's) at (x, y), w x h, to (tx, ty), tw x th of it, never larger; the rest of it in `r`, `g`,
    // `b`. The bindings, the scissor and the clear colour are put back. false: nothing was done
    bool put(GLuint framebuffer, int x, int y, int w, int h, int tx, int ty, int tw, int th, float r = 0, float g = 0, float b = 0) {
        if (w < 1 || h < 1 || tw < 1 || th < 1 || tw > w || th > h || tx < 0 || ty < 0) return false;
        GLint was_read = 0, was_draw = 0;
        GLfloat was_clear[4] = {};
        GLboolean mask[4] = {};
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &was_read);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &was_draw);
        glGetFloatv(GL_COLOR_CLEAR_VALUE, was_clear);
        glGetBooleanv(GL_COLOR_WRITEMASK, mask);
        const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
        if (scissor) glDisable(GL_SCISSOR_TEST);
        if (fbo_ == 0) glGenFramebuffers(1, &fbo_), glGenRenderbuffers(1, &colour_);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo_);
        if (w_ != w || h_ != h) {  // (as large as the source, so that a strip sliding in does not make another each frame)
            GLint was = 0;
            glGetIntegerv(GL_RENDERBUFFER_BINDING, &was);
            glBindRenderbuffer(GL_RENDERBUFFER, colour_);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
            glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, colour_);
            glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(was));
            w_ = w, h_ = h;
        }
        glBlitFramebuffer(x, y, x + w, y + h, 0, 0, tw, th, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffer);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(r, g, b, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glBlitFramebuffer(0, 0, tw, th, tx, ty, tx + tw, ty + th, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glColorMask(mask[0], mask[1], mask[2], mask[3]);
        glClearColor(was_clear[0], was_clear[1], was_clear[2], was_clear[3]);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(was_read));
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(was_draw));
        if (scissor) glEnable(GL_SCISSOR_TEST);
        return true;
    }
    void free() {
        if (fbo_ != 0) glDeleteFramebuffers(1, &fbo_), glDeleteRenderbuffers(1, &colour_);
        fbo_ = colour_ = 0, w_ = h_ = 0;
    }

private:
    GLuint fbo_ = 0, colour_ = 0;
    int w_ = 0, h_ = 0;
};

}  // namespace rac::screen
