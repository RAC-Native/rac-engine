// rac::edit::Overlay: what the edit mode draws over the game's picture (docs/editor.md, "The in-game edit mode", step E3),
// as lines on the picture. The game hands it the view the picture was drawn with (its view-projection, GL clip space: x, y,
// z in -w..w, the picture's y up) and the rectangle the 3D view fills in the picture; the overlay turns shapes in the
// level's space (a box, a sphere, a path, the move gizmo) into segments in the picture's pixels (y down, as a screenshot's
// rows), cut where they cross the near plane or leave the picture. The game paints them (rac1: its debug menu's ImGui
// foreground list) and can send them to the editor, which checks a screenshot against them.
//
// Geometry only: no renderer, no game. The same segments for any game whose view is a GL view-projection.
#ifndef RAC_EDIT_EDIT_OVERLAY_H
#define RAC_EDIT_EDIT_OVERLAY_H

#include <array>
#include <cstdint>
#include <vector>

namespace rac::edit {

// One segment on the picture: its ends in pixels (x right, y down from the picture's top left), its colour (0xAABBGGRR, as
// ImGui's IM_COL32) and its width in pixels
struct Segment {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::uint32_t rgba = 0;
    float width = 1.0f;
};

// The colours the edit mode uses (0xAABBGGRR)
namespace colour {
constexpr std::uint32_t kSelected = 0xffffffffu;  // the selection's outline: white
constexpr std::uint32_t kTrigger = 0xdc28a0ffu;   // trigger boxes: orange
constexpr std::uint32_t kPath = 0xdcffd040u;      // paths: light blue
constexpr std::uint32_t kAxisX = 0xff4040ffu;     // the gizmo's arrows: x red, y green, z blue
constexpr std::uint32_t kAxisY = 0xff40ff40u;
constexpr std::uint32_t kAxisZ = 0xffff6040u;
constexpr std::uint32_t kPlane = 0xc040ffffu;     // the gizmo's square in the xy plane: yellow
}  // namespace colour

class Overlay {
public:
    // A new picture: `view_proj` column-major (GL's, glm's value_ptr), the 3D view's rectangle in the picture's pixels (x, y
    // from the top left, its width and height) and the picture's own size (the segments are cut to it). The segments of
    // the last picture are dropped.
    void begin(const float view_proj[16], const float rect[4], float picture_w, float picture_h);

    // A line between two points of the level
    void line(const float a[3], const float b[3], std::uint32_t rgba, float width = 2.0f);
    // A box's 12 edges, corners lo and hi
    void box(const float lo[3], const float hi[3], std::uint32_t rgba, float width = 2.0f);
    // A sphere as its three great circles (about x, y and z), `steps` segments each
    void sphere(const float centre[3], float radius, std::uint32_t rgba, float width = 2.0f, int steps = 24);
    // Points joined in their order
    void path(const std::vector<std::array<float, 3>>& points, std::uint32_t rgba, float width = 2.0f);
    // The move gizmo at `at`: three arrows of length `size` along +x, +y and +z (a head of two strokes each) and a square
    // in the xy plane between the x and y arrows (a third of `size` on its side)
    void gizmo(const float at[3], float size, float width = 3.0f);

    // Where a point of the level falls on the picture; false when it is behind the near plane
    bool project(const float p[3], float& x, float& y) const;
    // How far in front of the view a point is (its clip w: the distance along the view's axis for a perspective view)
    float depth(const float p[3]) const;

    const std::vector<Segment>& segments() const { return segs_; }
    void clear() { segs_.clear(); }

private:
    void clip_line(const double a[4], const double b[4], std::uint32_t rgba, float width);
    void to_clip(const float p[3], double out[4]) const;
    double m_[16] = {};
    double rect_[4] = {};
    double pw_ = 0, ph_ = 0;
    std::vector<Segment> segs_;
};

// The gizmo under the cursor, and dragged by it (step E5). Its parts: an arrow (moves along that axis) or the square (moves
// in the level's xy plane).
enum class GizmoPart { kNone, kX, kY, kZ, kXY };
// The part of the gizmo drawn at `at` with `size` (Overlay::gizmo's) under the picture's point (px, py): the nearest arrow
// within `within` pixels, else the square when the point is inside it. `o` holds the view the picture was drawn with.
GizmoPart gizmo_hit(const Overlay& o, const float at[3], float size, float px, float py, float within = 8.0f);
// Where the ray from `from` along `dir` (length 1) holds that part: the point of its axis nearest the ray, or of its plane
// under it. A drag moves the entity by this point's change since the button went down. False when the ray gives none (it
// runs along the axis, or never meets the plane).
bool gizmo_point(GizmoPart part, const double at[3], const double from[3], const double dir[3], double out[3]);

}  // namespace rac::edit

#endif
