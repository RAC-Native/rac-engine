// Waves on the water around the view (docs/water.md): a square grid of heights over the world's x, y (z is up), each tick moved by
// the wave equation, so that what falls into the water, walks through it or bursts over it makes rings that spread, cross and die.
// Drawing only: nothing here is read by a game's simulation, and two players online may well see different ripples.
//
// A game, once per game tick:
//   waves.centre(x, y);                  the grid follows the view, by whole cells: the waves stay where they are in the world
//   bodies.begin();
//   bodies.move(waves, key, body, level) for everything that moves near the water, level from Surface (or its own knowledge)
//   bodies.end();
//   waves.drop(...)                      for an explosion, a shot
//   waves.step();
// then, for a frame, texels() into an R32G32F texture of size() x size() texels, unless quiet(); the shader reads box().
#pragma once

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace rac::water {

struct WaveParams {
    int size = 256;           // cells a side (whole fours)
    float cell = 0.125f;      // a cell in world units
    float speed = 4.0f;       // how fast a ring spreads, units a second
    float tick = 1.0f / 60;   // a step, seconds
    float half_life = 0.9f;   // seconds in which a wave loses half its height (besides what spreading takes)
    float foam_half_life = 0.8f;  // seconds in which the foam a steep crest left loses half of itself
    float max_height = 0.6f;  // no wave is higher or deeper than this
    int border = 24;          // the cells at the edge that swallow the waves, so that none comes back from it
};

class Waves {
public:
    explicit Waves(const WaveParams& p = {});

    // Flat water, the grid where it was
    void reset();
    // The grid around x, y; the waves already on it stay in their place, cells new to it are flat
    void centre(float x, float y);
    // A drop: the water pushed `height` up (down: negative) in the middle of a circle, its ring the other way: no water is added
    void drop(float x, float y, float radius, float height);
    // One tick
    void step();

    // No wave worth drawing: the texture and the shader's work can be left out
    bool quiet() const { return quiet_; }
    int size() const { return n_; }
    float cell() const { return p_.cell; }
    // The heights, row after row along x; texel (i, j) lies at x0() + i cell(), y0() + j cell()
    const float* heights() const { return h_.data(); }
    // How much foam lies on each cell, 0..1: made where a crest is steep, there for a while after the wave has gone on
    const float* foam() const { return foam_.data(); }
    // The two side by side (height, foam), as the shader's uWvMap wants them: 2 size() size() floats
    void texels(std::vector<float>& out) const;
    float x0() const { return static_cast<float>(ox_) * p_.cell; }
    float y0() const { return static_cast<float>(oy_) * p_.cell; }
    // What the shader's uWvBox wants (water_glsl.h): the corner, cells a unit, how strong the waves are seen (0: off)
    std::array<float, 4> box(float strength) const;
    // The height at a point (0 outside the grid): for tests and tools
    float at(float x, float y) const;
    // Whether a circle touches the grid (not `near`: windows.h defines that word away)
    bool touches(float x, float y, float radius) const;
#ifndef near
    // (its name until 0.1.29, for the games that still say it)
    bool near(float x, float y, float radius) const { return touches(x, y, radius); }
#endif
    const WaveParams& params() const { return p_; }

private:
    using Rows = std::vector<uint8_t>;  // a grid's rows: 0 all of it is 0, 1 perhaps not. Rows of nothing cost nothing
    float wave_row(int j);
    bool foam_row(int j);
    float highest(const std::vector<float>& g, const Rows& on) const;
    void scroll(std::vector<float>& g, Rows& on, int sx, int sy);
    WaveParams p_;
    int n_;
    int64_t ox_ = 0, oy_ = 0;            // the first cell's place in the world, in cells
    std::vector<float> h_, prev_, tmp_;  // now, a tick ago, the next
    std::vector<float> foam_, foam2_;    // the foam, and the next tick's
    std::vector<float> keep_;            // along one side: how much of its speed a cell keeps a tick, less in the border
    Rows h_on_, prev_on_, tmp_on_, foam_on_, foam2_on_;
    std::vector<float> top_;             // each row's highest, of the tick being made
    float k_ = 0.0f;                     // (speed tick / cell)^2
    float fade_ = 0.0f;                  // the foam's, a tick
    bool quiet_ = true;
    bool foamy_ = false;                 // there is foam somewhere
};

// The water's own surface near the grid, from its triangles: how high it stands at a point
class Surface {
public:
    void clear() { tris_.clear(), boxes_.clear(); }
    // Three corners x, y, z; steep and empty ones are left out
    void triangle(const float* a, const float* b, const float* c);
    // The surface over or under x, y nearest to z, at most `reach` away; false: none
    bool level(float x, float y, float z, float reach, float* out) const;
    size_t size() const { return tris_.size(); }

private:
    struct Tri { float a[3], u[2], v[2], du, dv, inv; };  // (a corner, two sides, their rise, 1 / area)
    struct Boxes { float x0[4], y0[4], x1[4], y1[4]; };   // (four triangles' boxes, looked at together)
    std::vector<Tri> tris_;
    std::vector<Boxes> boxes_;
};

// Something that moves: an upright capsule, from z0 to z1 (its axis' ends; a ball has both the same) with a radius
struct Body {
    float x = 0, y = 0, z0 = 0, z1 = 0, radius = 0;
};

// What moves through the water. A body pushes the water down where the surface cuts it. Each tick that hollow is taken away from
// where the body was and made where it is, so a body that stands still makes nothing, one that walks draws a wake, and one that
// falls in or jumps out makes a ring by itself. One so fast that it is over the water one tick and under it the next makes the ring where
// it went through. One left out for up to kAway ticks (not drawn just then) goes on from where it was last: its splash is not lost
class Bodies {
public:
    static constexpr uint32_t kAway = 30;
    // depth: how deep a body's hollow is, a share of the radius of its cut
    explicit Bodies(float depth = 0.3f) : depth_(depth) {}
    void begin() { ++tick_; }
    // `key` tells one body from another (its address, its slot). The first tick a body is seen does nothing: it may have been there
    // before. `dry` for one with no water near. A jump over more than `far` units is a teleport, not a move
    void move(Waves& w, uint64_t key, const Body& b, float level);
    void dry(uint64_t key, const Body& b);
    // Forgets what was not seen for kAway ticks
    void end();
    void clear() { seen_.clear(); }
    size_t size() const { return seen_.size(); }

private:
    struct Seen { float x, y, z, cut, depth, over; uint32_t tick; };  // (cut: the radius of what the surface cuts, 0 out of the water; over: how far its middle stands over it)
    void put(Waves* w, uint64_t key, const Body& b, float cut, float over);
    std::unordered_map<uint64_t, Seen> seen_;
    float depth_;
    uint32_t tick_ = 0;
};

// The radius of the circle in which a level surface cuts a body, 0 when it does not
float cut_radius(const Body& b, float level);

}  // namespace rac::water
