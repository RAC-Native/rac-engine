// What rac2's GPU core reached outside the GS (docs/gs.md section 10), as the engine's core reaches it.
//   - The MRP (rac2's runtime/mrp): the core's MRP code is kept, compiled with RAC_GS_GPU_MRP (G4: rac2's MRP headers and code
//     behind these hooks); without it, the default, the ties' and tfrags' paths are left out and the rest of the MRP stays off
//     (its switches, RAC2_RENDERER=mrp's, never on: caps().mrp is false on a device without init_mrp).
//   - What the game reads from a primitive's marks (rac2: moby, wide, sub, fx, fx_id; the replica keeps them as Primitive::marks).
//   - The VU1 program that kicked a primitive (its code's hash), the HUD's squeeze, the race checker (testing).
// Each null answer is what rac2's core sees with the MRP off (tests/gs/rac2_core_stubs.cpp's), so G2b compares like with like.
#pragma once

#include <rac/gs/gs_replica.h>

#include <atomic>
#include <cstdint>
#include <vector>

#ifndef RAC_GS_GPU_MRP
#define RAC_GS_GPU_MRP 0
#endif
#if RAC_GS_GPU_MRP
// (the game's header: its MRP's records' types and the functions that read them, as rac::gs_gpu::mrp:: and
// rac::gs_gpu::formats:: -- rac2's: tests/gs/g4/rac_gs_gpu_mrp.h)
#include <rac_gs_gpu_mrp.h>
#endif

namespace rac::gpu {
class Device;
}
namespace rac::gs_gpu {

// A primitive's marks, as the game reads them (rac2's gs_emu Primitive fields)
struct PrimMarks {
    bool moby = false;  // kicked by the moby VU1 program
    bool wide = false;  // from a substituted chain: drawn past the frame's sides
    std::uint8_t sub = 0;  // 1 from a substitute, 2 from the real range it stands for
    std::uint8_t fx = 0;   // kicked inside an effects range: its kind
    std::uint32_t fx_id = 0;
};

// Where a scene of the game's own renderer (rac/scene) goes: the picture of the MRP's 3D at its place in the GS's order.
// With GsDeviceExtras::scene_frame() outside the MRP, the marker also needs ZBUF. The game supplies its GS depth transform
// (near_z here is zero). The viewport includes the margins, as does a full-width scissor. The marker is
// a gs::Primitive of type kScene: `group` the game's id, `st` the state in force there (FRAME, SCISSOR, XYOFFSET), no vertices
constexpr int kScene = 100;  // (far from the games' own markers: RAC1's 7 to 10, RAC3's 11)
struct SceneTarget {
    rac::gpu::Device* device = nullptr;  // the one the GS is drawn with (the facade's)
    int slot = 0;                        // of kGsSlots: its commands are being recorded
    std::uint32_t w = 0, h = 0;          // the target's pixels; 0: there is none, scene_draw does not follow
    float sx = 1, sy = 1;                // its pixels in one of the GS's
    float x0 = 0, y0 = 0;                // the GS's window coordinates at its top left (XYOFFSET)
    // the picture a game's view fills, in its pixels: around the GS's (2048, 2048), as far as its top left each way, and the half
    // pixel the GS's own vertices are moved by. Not the whole target, which has rows no game shows
    float view_x = 0, view_y = 0, view_w = 0, view_h = 0;
    std::int32_t clip_x = 0, clip_y = 0;  // the scissor, in its pixels
    std::uint32_t clip_w = 0, clip_h = 0;
    float near_z = 0.125f;               // its depth is this over the GS's w: scene::View::near_z, View::Depth reversed (the view's
                                         // depth in another unit than w: near_z in that unit)
    float z_max = 4294967295.0f;  // the largest GS Z for this frame, from ZBUF.PSM
};

// The look's mark (docs/graphics.md): a primitive of type kScene whose `group` has kLookMark, where a frame's solid 3D is all drawn and its
// effects are not yet: the core asks the game for the frame's view and sun under that number, and draws the sun's shadows there
// (set_sun_shadows) and its rays once the 3D is over (set_sun_rays). A game sends it only while one of them is on
constexpr std::uint32_t kLookMark = 0x80000000u;
struct LookView {
    // the view the frame's 3D was drawn with: its axes in the world (unit; `down` toward the picture's lower rows) and its eye; its
    // tangents are view_tan_x() and view_tan_y() where they are 0 here
    float right[3] = {1, 0, 0}, down[3] = {0, 0, -1}, ahead[3] = {0, 1, 0}, eye[3] = {};
    float tan_x = 0, tan_y = 0;
    float fog_near = 0, fog_far = 0, clear_near = 1, clear_far = 1;  // what the fog leaves of a colour at two distances (far <= near: no fog)
    float to[3] = {0, 0, 1};                                         // toward the sun, unit
    float weight = 0;                                                // its shadows' and rays': 0 none .. 1 (rac/look/sun.h)
    float key[3] = {}, away = 0;                                     // its light as the level's sets hold it, and for the faces turned away
    float rays = 1, shadows = 0.7f;                                  // how strong each is on this level
};

struct Hooks {
    virtual ~Hooks() = default;
    virtual PrimMarks marks(const gs::Primitive& p) { (void)p; return {}; }
    // the VU1 program at micro page `page` (its code's hash; 0 unknown)
    virtual std::uint64_t program_hash(std::uint32_t page) { (void)page; return 0; }
    // the HUD's horizontal squeeze (rac2's widescreen HUD: 1 none)
    virtual float hud_squeeze() { return 1.0f; }
    // First draw over a complete uploaded 2D background. Opt this buffer
    // into the MRP display resolution until it receives 3D geometry again.
    virtual bool starts_ui_pass(const gs::Primitive&) { return false; }
    // A scaled replica target the game saves and restores as an image.
    // Requires a device supporting equal-position copy_image.
    virtual bool preserve_scaled_store(std::uint32_t) { return false; }
    // (testing) the local memory's bytes [lo, hi) read or written by the drawing (rac2's RAC2_RACE_CHECK); null: none
    virtual bool race_checking() { return false; }
    virtual void race_check(std::uint32_t lo, std::uint32_t hi, bool write, const char* what) { (void)lo, (void)hi, (void)write, (void)what; }
    // ---- the MRP (null: off) ----
    virtual int chain_2d_mode() { return 0; }
    virtual int moby_draw_mode() { return 0; }
    virtual bool texture_assets_start() { return false; }
    virtual bool texture_assets_ready() { return false; }
    virtual bool world_native_on() { return false; }
    virtual bool world_assets_start() { return false; }
    // A scene's marker met, both on the thread that calls Backend::draw, inside that call. The core draws each primitive it is given
    // once, in order: scene_prepare is called exactly once a marker, whatever can be drawn, outside any rendering (the renderers'
    // begin_frame, the uploads); scene_draw at once after it, inside the target's rendering, the viewport SceneTarget's view
    // and the scissor its clip (the game may set its own), or not at all: nothing may depend on it. One marker a slot: a renderer's
    // begin_frame starts its slot's memory again. Not called with a device that is not the facade's
    virtual void scene_prepare(std::uint32_t id, const SceneTarget& t) { (void)id, (void)t; }
    virtual void scene_draw(std::uint32_t id, const SceneTarget& t) { (void)id, (void)t; }
    // Asked right after a marker's scene_prepare: the GS's Z of a point at w in that scene's projection, at_far + per_q / w. What follows
    // finds its depth from its Z by it (the mobys, the EE's 3D), as it did by the ground's own vertices, which a drawn scene no longer
    // sends. False: the last known stays
    virtual bool scene_z(std::uint32_t id, double& at_far, double& per_q) { (void)id, (void)at_far, (void)per_q; return false; }
    // the frame's view and sun of a kLookMark (`id` without that bit); false: nothing is drawn for it
    virtual bool look_view(std::uint32_t id, LookView& out) { (void)id, (void)out; return false; }
    // the view's tangents (the MRP's ambient occlusion's projection; 0: unknown)
    virtual float view_tan_x() { return 0.0f; }
    virtual float view_tan_y() { return 0.0f; }
#if RAC_GS_GPU_MRP
    // ---- the MRP's records, read by the game's code (the module needs the game's types, never its symbols: docs/gs-g6.md 0c) ----
    // A native object's material in the game's fragment shader. Zero keeps the ordinary pipeline.
    // 1 .. 255 a surface, 256 point lights only. The upper half of the mip word is free.
    virtual std::uint16_t moby_material(const gs::Primitive&, const mrp::TieDraw*) { return 0; }
    // a tie's (or moby's) triangles: group `group`'s, at XYOFFSET `xyoffset`, flat or not; null: none
    virtual void tie_triangles(const mrp::TieDraw& d, std::uint32_t group, std::uint64_t xyoffset, bool flat, std::vector<gs::Vertex>& out) {
        (void)d, (void)group, (void)xyoffset, (void)flat;
        out.clear();
    }
    // a tfrag's (adc: each vertex's ADC bit, if asked); null: none, false
    virtual bool tfrag_triangles(const mrp::TfragDraw& d, std::uint32_t group, std::uint64_t xyoff, bool flat, std::vector<gs::Vertex>& out,
                                 std::vector<std::uint8_t>* adc) {
        (void)d, (void)group, (void)xyoff, (void)flat, (void)adc;
        out.clear();
        return false;
    }
    // a tie's colours (null: none)
    virtual const std::vector<std::uint32_t>& tie_col(const mrp::TieDraw& d) {
        (void)d;
        static const std::vector<std::uint32_t> none;
        return none;
    }
    // a native moby's matrices and colours, made on the CPU (null: none)
    virtual void moby_native_cpu(const mrp::TieDraw& d, std::vector<std::uint32_t>& mv, std::vector<std::uint32_t>& col) {
        (void)d, mv.clear(), col.clear();
    }
    // an exported texture by its image's hash (its mip levels and id); null: none
    virtual const mrp::Texture* texture_asset(std::uint64_t hash, int& mip, std::uint64_t& id) { (void)hash, (void)mip, (void)id; return nullptr; }
    // the native world's texture for a tie template's group (its id); null: none
    virtual const mrp::Texture* world_group_texture(const mrp::TieTemplate& t, std::uint32_t group, std::uint64_t& id) {
        (void)t, (void)group, (void)id;
        return nullptr;
    }
#endif
};

// The game's hooks (null: the defaults above). Set before the core is made, kept for its life.
void set_hooks(Hooks* h);
Hooks& hooks();

// The names rac2's core calls them by
namespace mrp {
#if !RAC_GS_GPU_MRP
struct Texture;  // (an exported texture: the game's, RAC_GS_GPU_MRP's)
#endif
inline int chain_2d_mode() { return hooks().chain_2d_mode(); }
inline int moby_draw_mode() { return hooks().moby_draw_mode(); }
inline bool texture_assets_start() { return hooks().texture_assets_start(); }
inline bool texture_assets_ready() { return hooks().texture_assets_ready(); }
inline bool world_native_on() { return hooks().world_native_on(); }
inline bool world_assets_start() { return hooks().world_assets_start(); }
#if RAC_GS_GPU_MRP
inline void tie_triangles(const TieDraw& d, std::uint32_t group, std::uint64_t xyoffset, bool flat, std::vector<gs::Vertex>& out) {
    hooks().tie_triangles(d, group, xyoffset, flat, out);
}
inline bool tfrag_triangles(const TfragDraw& d, std::uint32_t group, std::uint64_t xyoff, bool flat, std::vector<gs::Vertex>& out,
                            std::vector<std::uint8_t>* adc) {
    return hooks().tfrag_triangles(d, group, xyoff, flat, out, adc);
}
inline const std::vector<std::uint32_t>& tie_col(const TieDraw& d) { return hooks().tie_col(d); }
inline void moby_native_cpu(const TieDraw& d, std::vector<std::uint32_t>& mv, std::vector<std::uint32_t>& col) { hooks().moby_native_cpu(d, mv, col); }
inline const Texture* texture_asset(std::uint64_t hash, int& mip, std::uint64_t& id) { return hooks().texture_asset(hash, mip, id); }
inline const Texture* world_group_texture(const TieTemplate& t, std::uint32_t group, std::uint64_t& id) { return hooks().world_group_texture(t, group, id); }
#endif
}  // namespace mrp
namespace vu1 {
inline std::uint64_t program_hash(std::uint32_t page) { return hooks().program_hash(page); }
}  // namespace vu1

}  // namespace rac::gs_gpu

