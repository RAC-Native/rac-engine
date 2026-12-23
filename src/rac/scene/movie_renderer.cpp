// rac/scene/movie_renderer.cpp: see movie_renderer.h
#include <rac/scene/movie_renderer.h>

#include <rac/scene/frame_data.h>

#include <cmath>
#include <cstring>

namespace rac::scene {

struct MovieRenderer::Impl {
    gpu::Device& dev;
    gpu::ShaderId first;
    FrameData data;
    gpu::Image* image = nullptr;
    bool there = false;
    Impl(gpu::Device& d, gpu::ShaderId f, int slots) : dev(d), first(f), data(d, slots) {}
};

MovieRenderer::MovieRenderer(gpu::Device& device, gpu::ShaderId first, int slots) : p_(std::make_unique<Impl>(device, first, slots)) {}
MovieRenderer::~MovieRenderer() {
    p_->dev.wait_idle();
    if (p_->image != nullptr) p_->dev.destroy(p_->image);
}
void MovieRenderer::begin_frame(int slot) { p_->data.begin(slot); }

bool MovieRenderer::picture(std::span<const std::uint8_t> planes, int width, int height) {
    Impl& r = *p_;
    const auto w = static_cast<std::uint32_t>(width), h = static_cast<std::uint32_t>(height);
    const std::size_t bytes = std::size_t{w} * h + std::size_t{2} * ((w + 1) / 2) * ((h + 1) / 2);
    if (width <= 0 || height <= 0 || planes.size() < bytes) return false;
    if (r.image == nullptr || r.image->w != w || r.image->h != h) {
        if (r.image != nullptr) r.dev.wait_idle(), r.dev.destroy(r.image);
        r.there = false;
        r.image = r.dev.make_image(gpu::ImageKind::Target, w, h, 1, 1);
        if (r.image == nullptr) return false;
    }
    const FrameData::Place at = r.data.add(planes.first(bytes));  // (the buffers' sizes are whole words)
    if (at.buffer == nullptr) return false;
    const std::int32_t push[3] = {static_cast<std::int32_t>(at.first), width, height};
    gpu::Bindings b;
    b.buffers[0] = at.buffer;
    std::memcpy(b.push, push, sizeof push);
    b.push_size = sizeof push;
    gpu::PipeKey key;
    key.vs = r.first + kMovieVert, key.fs = r.first + kMovieConvert;
    const float none[4] = {0, 0, 0, 1};
    r.dev.begin_rendering(r.image, nullptr, none, nullptr);
    r.dev.set_viewport(0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1);
    r.dev.set_scissor({0, 0, w, h});
    r.there = r.dev.draw(key, b, 0, 3);
    r.dev.end_rendering();
    r.dev.sample(r.image);
    return r.there;
}

bool MovieRenderer::draw(const gpu::Rect& area) {
    Impl& r = *p_;
    if (!r.there || area.w == 0 || area.h == 0) return false;
    r.dev.set_viewport(static_cast<float>(area.x), static_cast<float>(area.y), static_cast<float>(area.w), static_cast<float>(area.h), 0, 1);
    r.dev.set_scissor(area);
    gpu::Bindings b;
    b.frame = r.image, b.frame_sampler.linear = 1;
    gpu::PipeKey key;
    key.vs = r.first + kMovieVert, key.fs = r.first + kMovieFrag;
    return r.dev.draw(key, b, 0, 3);
}

gpu::Rect movie_area(std::uint32_t w, std::uint32_t h, float shape) {
    const auto whole = [](float v) { return static_cast<std::uint32_t>(std::lround(v)); };
    const std::uint32_t aw = std::min(w, whole(static_cast<float>(h) * shape)), ah = std::min(h, whole(static_cast<float>(w) / shape));
    return {static_cast<std::int32_t>((w - aw) / 2), static_cast<std::int32_t>((h - ah) / 2), aw, ah};
}

}  // namespace rac::scene
