// A groom (docs/fur.md): a model's fur described by a few guides placed by hand in its bind pose, each a point, the
// direction the hair lies there and its length. Every vertex takes the guides near it, blended; the fur is limited to
// parts of the model's textures (rectangles in UV) and to a box, so that eyes, clothes and gloves have none.
//
// The file, one entry a line (# a comment; lengths and positions in the model's own units):
//   mirror y                              every guide counts on the other side of y = 0 too
//   box <x0> <y0> <z0> <x1> <y1> <z1>     fur only inside (several: any of them)
//   uv <texture> <u0> <v0> <u1> <v1>      fur only on these parts of the class's local texture (several: any of them)
//   bare <texture> <u0> <v0> <u1> <v1>    never here
//   guide <x> <y> <z>  <dx> <dy> <dz>  <length>
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rac::fur {

using Vec3 = std::array<float, 3>;

struct Guide {
    Vec3 pos{}, dir{};
    float length = 0.0f;
};

// What a vertex carries: the hair's direction (a unit vector along the surface, or zero) and its length (0: no fur)
struct Hair {
    Vec3 dir{};
    float length = 0.0f;
};

class Groom {
   public:
    // False with why (the line's number first) when a line is not understood
    static bool parse(std::string_view text, Groom& out, std::string& error);

    bool empty() const { return guides_.empty(); }
    float max_length() const { return max_length_; }
    const std::vector<Guide>& guides() const { return guides_; }  // (the mirrored ones included)

    // The hair at a bind-pose position with its unit normal, on `texture` at (u, v) (taken modulo 1)
    Hair at(const Vec3& pos, const Vec3& normal, int texture, float u, float v) const;

   private:
    struct Box {
        Vec3 lo{}, hi{};
    };
    struct Area {
        int texture = 0;
        std::array<float, 4> r{};
        bool bare = false;
    };
    std::vector<Guide> guides_;
    std::vector<Box> boxes_;
    std::vector<Area> areas_;
    float max_length_ = 0.0f;
};

// A hair packed as four normalized signed bytes (direction, length / max_length) for a vertex attribute
std::array<std::int8_t, 4> pack(const Hair& h, float max_length);

}  // namespace rac::fur
