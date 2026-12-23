// rac/scene/movie_renderer.h: a movie's picture (rac/movie/movie.h, or any 4:2:0 one) drawn on rac::gpu::Device (docs/native-engine.md, N8).
// The planes go to the GPU as the decoder left them; it makes the colours once a picture, in an image of the movie's size.
#pragma once

#include <rac/facade/gpu_device.h>

#include <cstdint>
#include <memory>
#include <span>

namespace rac::scene {

// The shaders this renderer needs in the device's table, from `first` on
enum MovieShader : std::uint32_t {
    kMovieVert,     // movie.vert
    kMovieConvert,  // movie.frag, CONVERT
    kMovieFrag,     // movie.frag
    kMovieShaders
};

class MovieRenderer {
public:
    MovieRenderer(gpu::Device& device, gpu::ShaderId first, int slots);
    ~MovieRenderer();
    MovieRenderer(const MovieRenderer&) = delete;
    MovieRenderer& operator=(const MovieRenderer&) = delete;

    // Before a frame's picture, its slot already waited for
    void begin_frame(int slot);
    // The picture from now on: its y, cb and cr, no padding (movie::Picture::planes). Outside a rendering. Only when there is a new one
    bool picture(std::span<const std::uint8_t> planes, int width, int height);
    // It over `area` of the rendering, which the viewport and the scissor are left at; what is round it is the caller's to clear. False: there is none
    bool draw(const gpu::Rect& area);

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

// The largest rectangle of this shape in the middle of a view
gpu::Rect movie_area(std::uint32_t w, std::uint32_t h, float shape = 4.0f / 3.0f);

}  // namespace rac::scene
