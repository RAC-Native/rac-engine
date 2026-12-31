#pragma once
// rac/look/look.h — the look of a level under the modern lighting: the lights placed by hand, the glowing textures, the
// materials, the sun, the particles, read from the text files the games ship and the mods add (docs/editor.md, "The look").
// The format, its numbers' ranges and its rules are rac1's (src/game/render/mrp_lighting.cpp at dev, December 2026:
// docs/lighting.md, docs/materials.md), so a game that moves here reads the same set.
//
// Two stacks of files, each the base file and then the mods' layers in load order (the last one wins):
//   - the level's (data/lights/levelNN.txt, then each mod's look/levelNN.txt);
//   - every level's (data/lights/classes.txt, then look/classes.txt): moby lines only, added after the level's own where the
//     level has none for that class (emit) or class and texture (emissive, material), and only for the classes it has.
//
// Inside one file nothing replaces anything (two "particles embers" are two), but an emissive and a material line for the
// same texture are one entry: the glowing material. A later layer's line takes the place of the earlier layers' entry with
// the same key, keeping its position in the list (the shaders' slots are given in that order):
//   light, emit                  the entry with the same "id <name>", or the one its "was <x y z>" names by its place (an
//                                emit's: the offset, of the same kind and class); with neither, the line adds one
//   emissive, material           the kind, the class and the texture (either word replaces either)
//   sun, sun_rays, sun_rays_strength, sky, rain      the word
//   particles                    the kind: all of the earlier layers' lines of that kind
//   interior                     the same box; interior_set, noauto: the number (one kept)
// "remove <key>" drops earlier layers' entries: remove light|emit ... below (parse_remove). A base file has no layers below
// it: there "remove" is a line not understood.
//
// A file is written back line by line: a line whose entry was not edited keeps its bytes and its line ending, comments and
// lines not understood included.
//
// Text and floats: the conversions follow the thread's rounding mode, so a game whose threads round toward zero holds its
// own round-to-nearest scope around read() and save() (rac1: ps2fpu::NearestScope). No global state; not thread-safe.

#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace rac::look {

// Where an entry was read: a line of a file of a stack; line -1: nowhere, made since.
struct Src {
    bool classes = false;
    int layer = -1;
    int line = -1;
    bool operator==(const Src&) const = default;
};

// "light x y z r g b intensity radius flicker on [id <name>] [was x y z]"
struct Light {
    float pos[3] = {0.0f, 0.0f, 0.0f};
    float col[3] = {1.0f, 0.8f, 0.55f};
    float intensity = 1.0f;  // the colour's scale
    float radius = 8.0f;     // units
    float flicker = 0.0f;    // 0 steady .. 1 a flame's
    bool on = true;
    std::string id;
    bool has_was = false;
    float was[3] = {0.0f, 0.0f, 0.0f};
    Src src{};
};

// "emit <tie|shrub|moby> <class> <offset> <r g b> <intensity> <radius> [flicker] [down] [aim dx dy dz cone] [joint n] [id ...]
// [was x y z]": a light on every instance of a class
struct Emit {
    bool moby = false;
    bool shrub = false;
    int o_class = 0;
    float off[3] = {0.0f, 0.0f, 0.0f};
    float col[3] = {0.85f, 0.92f, 1.0f};
    float intensity = 1.0f, radius = 8.0f, flicker = 0.0f;
    float down = 0.0f;  // the share aimed straight down (0 every way alike, 1 a downward Lambert lobe)
    bool on = true;     // (an editor's: off - not written)
    int joint = -1;     // a moby's: the offset in that joint's frame; -1 its own position and rotation
    float aim[3] = {1.0f, 0.0f, 0.0f};
    float cone = 0.0f;    // the aim's half angle in degrees (0: no aim)
    bool global = false;  // every level's: the classes stack's
    std::string id;
    bool has_was = false;
    float was[3] = {0.0f, 0.0f, 0.0f};
    Src src{};
};

enum MatType : int { MAT_EMISSIVE = 0, MAT_METAL, MAT_WET, MAT_PUDDLE, MAT_LAVA, MAT_WATER, MAT_MUD, MAT_QUICKSAND, MAT_GRASS, MAT_GLASS, MAT_COUNT };
// (glass: a moby's half-transparent texture, with Per-Pixel Lighting on)
// "emissive <kind> <class> tex <n> [strength] [threshold]", "material <kind> <class> tex <n> <type> [a b c]
// [pixel <roughness> <strength> [coat] | leather <roughness> <strength>] [glow s [t]]" (pixel, leather: a moby's metal only, with
// Per-Pixel Lighting on. pixel: its numbers then; leather: its dark texels of little colour as hide and rubber, the rest as ever)
struct Surface {
    int kind = 1;  // 0 tfrag, 1 tie, 2 shrub, 3 moby, 4 surface
    int o_class = 0;
    int tex = 0;
    float strength = 1.0f;   // the original's colour x this (0..4)
    float threshold = 0.0f;  // the texels' brightest channel from which they glow (0..1; 0: the whole texture)
    int type = MAT_EMISSIVE;
    float p[3] = {0.0f, 0.0f, 0.0f};  // a material's parameters (material_params names them)
    float glow = 0.0f, glow_threshold = 0.0f;  // a material's glow (0: none)
    float px_rough = -1.0f, px_strength = 0.0f;  // "pixel": the roughness and strength under Per-Pixel Lighting (-1: p's)
    float px_coat = 0.0f;                        // its coat of lacquer (0 bare metal .. 1)
    float hide_rough = -1.0f, hide_strength = 0.0f;  // "leather" (-1: none; a line with "pixel" has none)
    bool global = false;
    Src src{};
};
struct MatParam {
    const char* name;
    float def, lo, hi;
};
const char* kind_name(int kind);               // "tfrag", ... ("?": none)
const char* material_name(int type);           // "emissive", "metal", ...
int material_type(const char* name);           // -1: not a type
const MatParam* material_params(int type);     // three (name nullptr: unused)
bool same_look(const Surface& a, const Surface& b);  // the same type and numbers, whatever texture they are for

enum ParticleKind : int { kPartDust, kPartAsh, kPartEmbers, kPartFireflies, kPartMotes, kPartRain, kPartSnow, kPartKinds };
const char* particle_kind_name(int kind);
// "particles <kind> <density> [r g b] [wind x y] [gust g] [box x0 y0 z0 x1 y1 z1] [source lava] [rise r] [keep]"
struct Particles {
    int kind = kPartDust;
    float density = 1.0f;
    bool has_col = false;
    float col[3] = {1.0f, 1.0f, 1.0f};
    float wind[2] = {0.0f, 0.0f};
    float gust = 0.0f;
    bool src_lava = false;
    float rise = 0.0f;
    bool has_box = false;
    float lo[3] = {0.0f, 0.0f, 0.0f}, hi[3] = {0.0f, 0.0f, 0.0f};
    bool keep = false;
    bool on = true;  // (an editor's: off - not written)
    Src src{};
};

// "interior x0 y0 z0 x1 y1 z1": a box the sun does not reach
struct Interior {
    float lo[3] = {0.0f, 0.0f, 0.0f}, hi[3] = {0.0f, 0.0f, 0.0f};
    Src src{};
};

// the lines of one value
struct SunTurn {
    bool on = false;
    float az = 0.0f, el = 45.0f;  // degrees
};
struct Sky {
    bool on = false;
    float rgb[3] = {0.0f, 0.0f, 0.0f};
};
struct SunRaysOff { bool off = false; };
struct SunRaysStrength { float k = 1.0f; };
struct Rain { bool on = false; };
struct NoAuto { int o_class = 0; };
struct InteriorSet { int n = 0; };

// "remove light id <name>" | "remove light <x y z>" | "remove emit <kind> <class> [id <name> | <offset>]" (neither: all of the
// class) | "remove emissive|material <kind> <class> tex <n>" | "remove particles <kind>" | "remove noauto <class>" |
// "remove interior_set <n>" | "remove interior <x0 y0 z0 x1 y1 z1>" | "remove sun|sky|rain|sun_rays|sun_rays_strength"
struct Remove {
    std::string word;
    Surface surface;        // (kind, o_class, tex; an emit's kind and class too)
    int n = 0;              // particles' kind, noauto's class, interior_set's number
    std::string id;
    bool has_at = false;
    float at[3] = {0.0f, 0.0f, 0.0f};
    Interior box;
};

using Entry = std::variant<std::monostate, Light, Emit, Surface, Particles, Interior, SunTurn, Sky, SunRaysOff, SunRaysStrength, Rain, NoAuto,
                           InteriorSet, Remove>;
// A line read (monostate: a comment, a blank line or one not understood). The numbers clamped to their ranges.
Entry parse_line(const std::string& line);
// An entry written (without a line ending), as rac1's Save writes it; "" for monostate.
std::string format(const Entry& e);

struct File {
    std::string name;  // whose it is ("shipped", a mod's), for the messages and an editor
    std::string path;
    std::optional<std::string> text{};  // its content, in place of the file's (an editor's, not saved yet); save() writes the file
};

class Look {
public:
    // ---- what the game draws from, and an in-game editor changes in place ----
    std::vector<Light> lights;
    std::vector<Emit> emits;        // the level's own first, then every level's (global)
    std::vector<Surface> surfaces;  // the same
    std::vector<Particles> particles;
    std::vector<Interior> interiors;
    std::vector<int> interior_sets;
    std::vector<int> noauto;
    SunTurn sun;
    Sky sky;
    bool sun_rays_off = false;
    float sun_rays_strength = 1.0f;
    bool rain = false;

    // Both stacks read (a file that is not there: an empty one), the first file of each the base. Every level's lines are
    // not in the lists until apply_classes().
    void read(std::vector<File> level, std::vector<File> classes);
    // Every level's lines added to emits and surfaces for the moby classes of `on_level` (sorted); taken out again.
    struct Applied { size_t emits = 0, surfaces = 0, skipped = 0; };
    Applied apply_classes(const std::vector<int>& on_level);
    void unapply_classes();

    // The lists written back: each entry to the line it came from, a new one to the base file of its stack (`global` chooses
    // the stack), or after the line of a later layer that would take it away. An entry gone from the lists loses its line, or,
    // where that line had replaced an earlier layer's, becomes the "remove" that keeps it away. Only files that change are
    // written; false when one could not be.
    bool save();

    // Base files only. Render the edited lists without touching disk, retaining inline comments
    // and enough digits to read edited floats exactly. The editor previews these same bytes.
    std::string edited_text(bool classes) const;

    // The comment lines at the top of a file save() makes (each ended by '\n').
    std::string level_header, classes_header;

    // What read() and save() have to say, a line each, for the game's log; the caller empties it.
    std::vector<std::string> notes;
    size_t folded = 0;  // emissive lines read as their material's glow (the level's stack)

    struct Line {
        std::string text;  // without its ending
        std::string end;   // "\n", "\r\n", or "" for a last line without one
        Entry entry;       // as read, folded
        bool live = false;       // in the lists (every level's: applied)
        bool overridden = false; // replaced or removed by a later layer
        bool replaces = false;   // an earlier layer's entry is replaced by it
        int folded_into = -1;    // an emissive line: the material line that took it; a line of one value: the later one that counts
        // what identifies a light or an emit across layers: its own place and id, and those of the one it replaced
        std::vector<std::string> ids;
        std::vector<std::vector<float>> places;
    };
    struct Layer {
        File file;
        bool exists = false;
        std::string bytes;  // as read
        std::vector<Line> lines;
    };
    const std::vector<Layer>& level_layers() const { return level_; }
    const std::vector<Layer>& classes_layers() const { return classes_; }

private:
    struct Ref { int layer = -1, line = -1; };
    void read_layer(Layer& l, bool base, bool classes);
    std::vector<Ref> merge(std::vector<Layer>& stack);
    bool save_stack(std::vector<Layer>& stack, bool classes, std::string* text = nullptr);

    std::vector<Layer> level_, classes_;
    std::vector<Ref> classes_order_;  // every level's entries after the merge
};

}  // namespace rac::look
