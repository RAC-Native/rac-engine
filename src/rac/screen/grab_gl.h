#pragma once
// rac/screen/grab_gl.h - the picture on the screen read back for a screen share (grab_vk.h's on OpenGL 3.3): halved by the GPU, then
// read through pixel buffers once their fence has passed, so nothing waits. Header-only, over the game's own OpenGL loader: include
// that before.
//
//   GlGrab grab;                                             // on the thread with the context:
//   if (screens->size(w, h, tw, th) && grab.free_slot() && screens->claim(now)) grab.take(framebuffer, x, y, w, h, tw, th);
//   grab.read([&](const uint8_t* px, int w, int h, int stride, bool bgra) { screens->give(px, w, h, stride, now, bgra, true); });
#include <cstdint>

namespace rac::screen {

class GlGrab {
public:
    static constexpr int kGrabHeight = 400;

    // the part of a framebuffer (0: the window's) at (x, y), w x h: the first row the bottom one. The framebuffer bindings and the
    // scissor are put back. false: the last ones are still on their way
    bool take(GLuint framebuffer, int x, int y, int w, int h, int to_w = 0, int to_h = 0) {
        if (w < 16 || h < 16) return false;
        Slot& s = slots_[next_];
        if (s.fence != nullptr) return false;
        GLint was_read = 0, was_draw = 0, was_pack = 0, was_align = 4;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &was_read);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &was_draw);
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &was_pack);
        glGetIntegerv(GL_PACK_ALIGNMENT, &was_align);
        const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
        if (scissor) glDisable(GL_SCISSOR_TEST);
        GLuint from = framebuffer;
        int steps = 0, tw = w, th = h;
        const int least = to_h > 0 ? to_h : kGrabHeight;
        const auto more = [&] { return th / 2 >= least || (to_h > 0 && (tw != to_w || th != to_h)); };
        do {
            const int fx = steps == 0 ? x : 0, fy = steps == 0 ? y : 0, fw = tw, fh = th;
            if (th / 2 >= least && steps + 1 < kMostSteps) tw /= 2, th /= 2;
            else if (to_h > 0) tw = to_w, th = to_h;
            Small& to = small_[steps];
            if (to.fbo == 0) glGenFramebuffers(1, &to.fbo), glGenRenderbuffers(1, &to.colour);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, from);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, to.fbo);
            if (to.w != tw || to.h != th) {
                GLint was = 0;
                glGetIntegerv(GL_RENDERBUFFER_BINDING, &was);
                glBindRenderbuffer(GL_RENDERBUFFER, to.colour);
                glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, tw, th);
                glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, to.colour);
                glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(was));
                to.w = tw, to.h = th;
            }
            glBlitFramebuffer(fx, fy, fx + fw, fy + fh, 0, 0, tw, th, GL_COLOR_BUFFER_BIT, GL_LINEAR);
            from = to.fbo;
            ++steps;
        } while (more() && steps < kMostSteps);
        if (s.buffer == 0) glGenBuffers(1, &s.buffer);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, s.buffer);
        const GLsizeiptr bytes = static_cast<GLsizeiptr>(tw) * th * 4;
        if (s.bytes != bytes) glBufferData(GL_PIXEL_PACK_BUFFER, bytes, nullptr, GL_STREAM_READ), s.bytes = bytes;
        glBindFramebuffer(GL_READ_FRAMEBUFFER, from);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, tw, th, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glPixelStorei(GL_PACK_ALIGNMENT, was_align);
        s.w = tw, s.h = th;
        s.fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        next_ = (next_ + 1) % kSlots;
        glBindBuffer(GL_PIXEL_PACK_BUFFER, static_cast<GLuint>(was_pack));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(was_read));
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(was_draw));
        if (scissor) glEnable(GL_SCISSOR_TEST);
        return s.fence != nullptr;
    }

    bool free_slot() const { return slots_[next_].fence == nullptr; }  // take() has room for another

    // the oldest picture taken, once the GPU is past it
    template <class Give>
    bool read(Give&& give) {
        for (int i = 0; i < kSlots; ++i) {
            Slot& s = slots_[(next_ + i) % kSlots];
            if (s.fence == nullptr) continue;
            const GLenum done = glClientWaitSync(s.fence, 0, 0);
            if (done != GL_ALREADY_SIGNALED && done != GL_CONDITION_SATISFIED) return false;
            glDeleteSync(s.fence);
            s.fence = nullptr;
            GLint was_pack = 0;
            glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &was_pack);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, s.buffer);
            const void* px = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, s.bytes, GL_MAP_READ_BIT);
            if (px != nullptr) {
                give(static_cast<const uint8_t*>(px), s.w, s.h, s.w * 4, false);
                glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
            }
            glBindBuffer(GL_PIXEL_PACK_BUFFER, static_cast<GLuint>(was_pack));
            return px != nullptr;
        }
        return false;
    }

    void free() {
        for (Small& t : small_) {
            if (t.fbo != 0) glDeleteFramebuffers(1, &t.fbo), glDeleteRenderbuffers(1, &t.colour);
            t = {};
        }
        for (Slot& s : slots_) {
            if (s.fence != nullptr) glDeleteSync(s.fence);
            if (s.buffer != 0) glDeleteBuffers(1, &s.buffer);
            s = {};
        }
        next_ = 0;
    }

private:
    static constexpr int kSlots = 3, kMostSteps = 5;
    struct Small {
        GLuint fbo = 0, colour = 0;
        int w = 0, h = 0;
    };
    struct Slot {
        GLuint buffer = 0;
        GLsizeiptr bytes = 0;
        GLsync fence = nullptr;
        int w = 0, h = 0;
    };
    Small small_[kMostSteps];
    Slot slots_[kSlots];
    int next_ = 0;
};

}  // namespace rac::screen
