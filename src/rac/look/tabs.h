#pragma once

// Optional ImGui view. Link edit.cpp, tabs.cpp and pick.cpp in the debug target
// only. The game owns one Tabs per view and synchronizes picture updates with draw().
#include <rac/look/edit.h>
#include <rac/level/gc_mobys.h>
#include <rac/level/world_frames.h>

#include <map>

namespace rac::look {
struct TextureKey {
    int kind = -1, cls = 0, tex = 0;
    auto operator<=>(const TextureKey&) const = default;
    bool matches(const Surface& s) const { return kind == s.kind && cls == s.o_class && tex == s.tex; }
};
struct Catalog {
    struct Class {
        int kind, id;
        level::Remap slots;
    };
    struct Image {
        int index;
        std::array<unsigned, 16 * 16> pixels;
    };
    std::vector<Class> world; // by WorldClass
    std::map<int, Class> mobys;
    std::shared_ptr<const level::MobyModels> models;
    std::map<TextureKey, Image> images;

    // One bank of tfrags or armor (no remap), or one class's slots.
    void bank(int kind, int id, std::span<const formats::Texture> textures, const level::Remap* slots = nullptr);
};

struct Instance {
    int kind, cls;
    scene::Placement place;
    float scale = 1; // moby vertex to world units
    scene::Sphere bounds;
};

struct Picture {
    scene::View view;
    scene::Vec3 hero;
    std::vector<Instance> instances;
    std::shared_ptr<const level::LevelModel> model;
    scene::DrawList draws;
    std::vector<scene::Placement> places;

    // Coordinates in the game's picture, top left (0,0), bottom right (1,1).
    TextureKey pick(const Catalog&, float u, float v, scene::Vec3& hit) const;
};

class Tabs {
public:
    Catalog catalog;
    Picture picture;
    Document doc;
    int number = -1;
    // Return true when the game needs to refresh its material table.
    bool draw(bool textures, float aspect);
    // For the native scene's material table only. Never save the highlight.
    std::shared_ptr<const Look> scene_look(bool visible) const;

private:
    std::optional<TextureKey> highlight() const;
    TextureKey hand_;
    scene::Vec3 hit_;
    bool picked_ = false, preview_ = false, markers_ = true, mouse_ = true, global_ = false;
    int lamp_ = -1, emitter_ = -1, type_ = MAT_EMISSIVE, filter_ = 0;
    int class_kind_ = 1, class_id_ = 0;
    bool drag_ = false;
    int only_class_ = -1;
    void select(TextureKey key);
    bool lights();
    bool textures();
    bool material();
};
} // namespace rac::look
