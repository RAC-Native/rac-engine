#include <rac/look/tabs.h>
#include <rac/look/scene.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace rac::look {
namespace {
using scene::Vec3;
namespace ui = ImGui;
struct Screen {
    ImVec2 origin, size;
    const scene::View& view;
    Screen(float aspect, const scene::View& v) : view(v) {
        const auto display = ui::GetIO().DisplaySize;
        size = {std::min(display.x, display.y * aspect), std::min(display.y, display.x / aspect)};
        origin = {(display.x - size.x) * .5f, (display.y - size.y) * .5f};
    }
    void marker(Vec3 p, const float* rgb, bool selected, bool on) const {
        auto dot = [&](Vec3 d) { return (p.x - view.eye.x) * d.x + (p.y - view.eye.y) * d.y + (p.z - view.eye.z) * d.z; };
        const float z = dot(view.forward);
        if (!(z > 0.01f)) return;
        const float u = .5f + .5f * dot(view.right) / (z * view.tan_x), v = .5f - .5f * dot(view.up) / (z * view.tan_y);
        if (!(u >= 0 && u <= 1 && v >= 0 && v <= 1)) return;
        ImVec2 at{origin.x + size.x * u, origin.y + size.y * v};
        auto* dl = ui::GetBackgroundDrawList();
        const float r = selected ? 9 + 2 * std::sin(static_cast<float>(ui::GetTime()) * 5) : 5;
        dl->AddCircleFilled(at, r + 1, IM_COL32(0, 0, 0, 220));
        dl->AddCircleFilled(at, r - 1, ui::ColorConvertFloat4ToU32({rgb[0], rgb[1], rgb[2], on ? 1.f : .25f}));
        dl->AddCircle(at, r, selected ? IM_COL32(255, 215, 45, 255) : IM_COL32_WHITE);
        if (!on) dl->AddLine({at.x - r, at.y - r}, {at.x + r, at.y + r}, IM_COL32_WHITE);
    }
};
void position(float* xyz, Vec3 v) {
    xyz[0] = v.x;
    xyz[1] = v.y;
    xyz[2] = v.z;
}
template <class T> bool bulb(T& l) {
    bool ch = ui::ColorEdit3("Colour", l.col);
    ch |= ui::SliderFloat("Intensity", &l.intensity, 0, 3, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    ch |= ui::SliderFloat("Radius", &l.radius, 1, 30, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    ch |= ui::SliderFloat("Flicker", &l.flicker, 0, 1, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    return ch;
}
bool types(int& type) {
    const char* names[MAT_COUNT];
    for (int i = 0; i < MAT_COUNT; ++i)
        names[i] = material_name(i);
    return ui::Combo("Material", &type, names, MAT_COUNT);
}
void set_type(Surface& s, int type) {
    const auto src = s.src;
    const bool global = s.global;
    const int kind = s.kind, cls = s.o_class, tex = s.tex;
    s = {};
    s.src = src;
    s.global = global;
    s.kind = kind;
    s.o_class = cls;
    s.tex = tex;
    s.type = type;
    if (type != MAT_EMISSIVE)
        for (int i = 0; i < 3; ++i)
            s.p[i] = material_params(type)[i].def;
}
} // namespace

std::optional<TextureKey> Tabs::highlight() const {
    if (preview_ && hand_.kind >= 0) return hand_;
    return {};
}

std::shared_ptr<const Look> Tabs::scene_look(bool visible) const {
    auto file = std::make_shared<Look>(doc.preview());
    if (auto key = highlight(); visible && key) {
        auto& mark = file->surfaces.emplace_back();
        mark.kind = key->kind;
        mark.o_class = key->cls;
        mark.tex = key->tex;
        mark.threshold = -1; // scene/shaders/material.glsl, RAC_LOOK_PREVIEW
    }
    return file;
}

void Tabs::select(TextureKey key) {
    hand_ = key;
    if (key.kind > 0 && key.cls < 65536) {
        class_kind_ = key.kind;
        class_id_ = key.cls;
    }
    global_ = false;
    for (const auto& s : doc.lines().surfaces)
        if (key.matches(s)) {
            global_ = s.global;
            break;
        }
}

bool Tabs::draw(bool texture_tab, float aspect) {
    if (number < 0 || !picture.model) {
        ui::TextWrapped("Waiting for a Native world frame. Use Vulkan, Native and Enhanced in a level.");
        return false;
    }
    const Screen screen(aspect, picture.view);
    const auto before = highlight();
    bool refresh = false;
    ui::Text("Level %d%s   %s", number, doc.dirty() ? " (not saved)" : "", doc.lines().level_layers()[0].file.path.c_str());
    if (doc.modified_by_mods()) ui::TextWrapped("Mods can override these edits. Save changes only the game files.");
    ui::BeginDisabled(!doc.dirty());
    if (ui::Button("Save")) {
        doc.save();
        refresh = true;
    }
    ui::EndDisabled();
    ui::SameLine();
    if (ui::Button("Reload")) {
        doc.reload();
        refresh = true;
    }
    ui::SameLine();
    ui::BeginDisabled(!doc.can_undo());
    if (ui::Button("Undo")) {
        doc.undo();
        refresh = true;
    }
    ui::EndDisabled();
    if (refresh) lamp_ = emitter_ = -1;
    ui::SameLine();
    ui::TextWrapped("%s", doc.status.empty() ? "Both tabs share Save and Reload. Previous files get .bak copies." : doc.status.c_str());

    ui::Checkbox("Pick with the mouse", &mouse_);
    ui::SameLine();
    bool centre = ui::Button("Take the crosshair");
    ImVec2 at = ui::GetIO().MousePos;
    const ImVec2 mid{screen.origin.x + screen.size.x * .5f, screen.origin.y + screen.size.y * .5f};
    auto* dl = ui::GetBackgroundDrawList();
    dl->AddCircle(mid, 5, IM_COL32_WHITE);
    if (centre) at = mid;
    if (centre || (mouse_ && ui::IsMouseClicked(0) && !ui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow) && !ui::IsAnyItemActive())) {
        const float u = (at.x - screen.origin.x) / screen.size.x, v = (at.y - screen.origin.y) / screen.size.y;
        if (u >= 0 && u <= 1 && v >= 0 && v <= 1) {
            select(picture.pick(catalog, u, v, hit_));
            picked_ = hand_.kind >= 0;
        }
    }
    ui::SameLine();
    if (picked_)
        ui::Text("Picked %.2f %.2f %.2f", hit_.x, hit_.y, hit_.z);
    else
        ui::TextDisabled("Click in the picture");
    if (!texture_tab && markers_) {
        const auto& file = doc.preview();
        for (size_t i = 0; i < file.lights.size(); ++i) {
            const auto& l = file.lights[i];
            screen.marker({l.pos[0], l.pos[1], l.pos[2]}, l.col, lamp_ == static_cast<int>(i), l.on);
        }
        for (const auto& e : file.emits)
            for (const auto& obj : picture.instances)
                if (obj.kind == (e.moby ? 3 : e.shrub ? 2 : 1) && obj.cls == e.o_class)
                    screen.marker(emitter_light(e, obj.place, 0).at, e.col, class_id_ == obj.cls && class_kind_ == obj.kind, true);
    }
    const bool changed = texture_tab ? textures() : lights();
    const bool active = ui::IsAnyItemActive();
    if (changed) doc.changed(active && drag_);
    drag_ = active && (drag_ || changed);
    return changed || refresh || before != highlight();
}

bool Tabs::lights() {
    auto& list = doc.lines().lights;
    auto hero = picture.hero;
    hero.z += 1.5f;
    bool ch = false;
    auto add = [&](Vec3 v) {
        lamp_ = static_cast<int>(list.size());
        position(list.emplace_back().pos, v);
        ch = true;
    };
    ui::Checkbox("Markers", &markers_);
    ui::SameLine();
    if (ui::Button("Add at Ratchet")) add(hero);
    ui::SameLine();
    if (ui::Button("Add at camera")) add(picture.view.eye);
    ui::SameLine();
    ui::BeginDisabled(!picked_);
    if (ui::Button("Add at the picked point")) add(hit_);
    ui::EndDisabled();
    if (ui::BeginListBox("Lights", {-1, ui::GetTextLineHeightWithSpacing() * 4})) {
        for (int i = 0; i < static_cast<int>(list.size()); ++i) {
            const auto& l = list[i];
            char label[144];
            std::snprintf(label, sizeof label, "%3d   %7.2f %7.2f %7.2f    radius %.1f  %s", i, l.pos[0], l.pos[1], l.pos[2], l.radius,
                          l.on ? "" : "off");
            if (ui::Selectable(label, lamp_ == i)) lamp_ = i;
        }
        ui::EndListBox();
    }
    if (lamp_ >= 0 && lamp_ < static_cast<int>(list.size())) {
        auto& l = list[lamp_];
        ch |= ui::DragFloat3("Position", l.pos, .05f);
        ch |= bulb(l);
        ch |= ui::Checkbox("On", &l.on);
        ui::SameLine();
        if (ui::Button("Move to Ratchet")) {
            position(l.pos, hero);
            ch = true;
        }
        ui::SameLine();
        if (ui::Button("Move to camera")) {
            position(l.pos, picture.view.eye);
            ch = true;
        }
        ui::SameLine();
        ui::BeginDisabled(!picked_);
        if (ui::Button("Move to the picked point")) {
            position(l.pos, hit_);
            ch = true;
        }
        ui::EndDisabled();
        ui::SameLine();
        if (ui::Button("Delete")) {
            list.erase(list.begin() + lamp_);
            lamp_ = -1;
            ch = true;
        }
    }
    ui::SeparatorText("Lights per object class");
    ui::PushID("emit");
    auto& emit = doc.lines().emits;
    if (ui::BeginCombo("Class", (std::string(kind_name(class_kind_)) + " " + std::to_string(class_id_)).c_str())) {
        auto item = [&](const Catalog::Class& c) {
            if (!c.kind) return;
            if (ui::Selectable((std::string(kind_name(c.kind)) + " " + std::to_string(c.id)).c_str())) {
                class_kind_ = c.kind;
                class_id_ = c.id;
            }
        };
        for (auto& c : catalog.world)
            item(c);
        for (auto& [id, c] : catalog.mobys)
            item(c);
        ui::EndCombo();
    }
    const bool known = class_kind_ == 3 ? catalog.mobys.contains(class_id_)
                                        : std::any_of(catalog.world.begin(), catalog.world.end(),
                                                      [&](const auto& c) { return c.kind == class_kind_ && c.id == class_id_; });
    ui::BeginDisabled(!known);
    if (ui::Button("Add for this class")) {
        emitter_ = static_cast<int>(emit.size());
        auto& e = emit.emplace_back();
        e.moby = class_kind_ == 3;
        e.shrub = class_kind_ == 2;
        e.o_class = class_id_;
        ch = true;
    }
    ui::EndDisabled();
    ui::SameLine();
    ui::TextDisabled("Pick an object in the picture or choose its class.");
    if (!emit.empty() && ui::BeginListBox("Emitters", {-1, ui::GetTextLineHeightWithSpacing() * 3})) {
        for (int i = 0; i < static_cast<int>(emit.size()); ++i) {
            const auto& e = emit[i];
            const int k = e.moby ? 3 : e.shrub ? 2 : 1;
            char label[128];
            std::snprintf(label, sizeof label, "%d   %s %d   %s", i, kind_name(k), e.o_class, e.global ? "classes.txt" : "this level");
            if (ui::Selectable(label, emitter_ == i)) {
                emitter_ = i;
                class_kind_ = k;
                class_id_ = e.o_class;
            }
        }
        ui::EndListBox();
    }
    if (emitter_ >= 0 && emitter_ < static_cast<int>(emit.size())) {
        auto& e = emit[emitter_];
        if (e.moby) ch |= ui::Checkbox("For every level (classes.txt)", &e.global);
        ch |= ui::DragFloat3("Offset", e.off, .02f);
        ch |= bulb(e);
        ch |= ui::SliderFloat("Down", &e.down, 0, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        ch |= ui::SliderFloat("Cone", &e.cone, 0, 179, "%.1f", ImGuiSliderFlags_AlwaysClamp);
        if (e.cone > 0) ch |= ui::DragFloat3("Aim", e.aim, .01f);
        if (ui::Button("Delete")) {
            emit.erase(emit.begin() + emitter_);
            emitter_ = -1;
            ch = true;
        }
    }
    ui::PopID();
    if (ui::CollapsingHeader("Emissive surfaces and materials")) ch |= material();
    return ch;
}

bool Tabs::material() {
    ui::Checkbox("Preview (pulsing magenta)", &preview_);
    if (hand_.kind < 0) {
        ui::SameLine();
        ui::TextDisabled("No surface in hand. Aim or choose a texture.");
        return false;
    }
    ui::SameLine();
    ui::Text("In hand: %s %d tex %d", kind_name(hand_.kind), hand_.cls, hand_.tex);
    if (auto it = catalog.images.find(hand_); it != catalog.images.end()) {
        ui::SameLine();
        ui::TextDisabled("(image %d)", it->second.index);
    }
    auto& marks = doc.lines().surfaces;
    auto find = [&](bool global) {
        return std::find_if(marks.begin(), marks.end(), [&](const auto& s) { return hand_.matches(s) && s.global == global; });
    };
    if (hand_.kind == 3) {
        ui::Checkbox("For every level (classes.txt)", &global_);
        ui::SameLine();
        ui::TextDisabled(global_ && find(false) != marks.end() ? "Overridden on this level" : "Choose the file to edit");
    }
    const auto it = find(global_);
    if (it == marks.end()) {
        types(type_);
        if (!ui::Button(type_ == MAT_EMISSIVE ? "Mark emissive" : "Give the material")) return false;
        auto& s = marks.emplace_back();
        s.kind = hand_.kind;
        s.o_class = hand_.cls;
        s.tex = hand_.tex;
        s.global = global_;
        set_type(s, type_);
        return true;
    }
    auto& s = *it;
    int type = s.type;
    bool ch = types(type);
    if (ch) set_type(s, type);
    ui::SameLine();
    if (ui::Button("Unmark")) {
        marks.erase(it);
        return true;
    }
    auto slider = [](const char* name, float& f, float lo, float hi) {
        return ui::SliderFloat(name, &f, lo, hi, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    };
    if (type == MAT_EMISSIVE) {
        ch |= slider("Strength", s.strength, 0, 4);
        ch |= slider("Threshold", s.threshold, 0, 1);
    } else {
        const auto* params = material_params(type);
        for (int i = 0; i < 3 && params[i].name; ++i)
            ch |= slider(params[i].name, s.p[i], params[i].lo, params[i].hi);
        if (type != MAT_LAVA) {
            ch |= slider("Glow", s.glow, 0, 4);
            if (s.glow > 0) ch |= slider("Glow threshold", s.glow_threshold, 0, 1);
        }
    }
    return ch;
}

bool Tabs::textures() {
    const bool ch = material();
    auto& marks = doc.lines().surfaces;
    if (!marks.empty() && ui::TreeNode("Marked")) {
        int i = 0;
        for (const auto& s : marks) {
            char label[144];
            std::snprintf(label, sizeof label, "%s   %s %d tex %d   %s##%d", s.global ? "classes.txt" : "level", kind_name(s.kind), s.o_class,
                          s.tex, material_name(s.type), i++);
            if (ui::Selectable(label, hand_.matches(s) && global_ == s.global)) {
                select({s.kind, s.o_class, s.tex});
                global_ = s.global;
            }
        }
        ui::TreePop();
    }
    ui::SeparatorText("Level textures");
    ui::SetNextItemWidth(130);
    ui::Combo("Kind", &filter_, "All\0tfrag\0tie\0shrub\0moby\0");
    ui::SameLine();
    ui::SetNextItemWidth(140);
    ui::InputInt("Class (-1 for all)", &only_class_);
    ui::SameLine();
    if (ui::Button("Reset")) {
        only_class_ = -1;
        filter_ = 0;
    }
    std::vector<decltype(catalog.images)::const_iterator> grid;
    for (auto it = catalog.images.begin(); it != catalog.images.end(); ++it) {
        const auto& k = it->first;
        if ((!filter_ || filter_ == k.kind + 1) && (only_class_ < 0 || only_class_ == k.cls)) grid.push_back(it);
    }
    if (ui::BeginChild("Images", {0, 0})) {
        const int cols = std::max(1, static_cast<int>(ui::GetContentRegionAvail().x / 96));
        ImGuiListClipper clip;
        clip.Begin((static_cast<int>(grid.size()) + cols - 1) / cols);
        while (clip.Step())
            for (int row = clip.DisplayStart; row < clip.DisplayEnd; ++row) {
                for (int col = 0; col < cols && row * cols + col < static_cast<int>(grid.size()); ++col) {
                    if (col) ui::SameLine();
                    const auto& [key, image] = *grid[row * cols + col];
                    ui::PushID(row * cols + col);
                    const auto p = ui::GetCursorScreenPos();
                    if (ui::Button("##image", {88, 72 + 2 * ui::GetTextLineHeight()})) select(key);
                    auto* d = ui::GetWindowDrawList();
                    for (int y = 0; y < 16; ++y)
                        for (int x = 0; x < 16; ++x) {
                            const float a = p.x + 12 + 4 * x, b = p.y + 4 + 4 * y;
                            d->AddRectFilled({a, b}, {a + 4, b + 4}, image.pixels[y * 16 + x]);
                        }
                    char title[48];
                    std::snprintf(title, sizeof title, "%s %d\ntex %d", kind_name(key.kind), key.cls, key.tex);
                    d->AddText({p.x + 4, p.y + 68}, ui::GetColorU32(ImGuiCol_Text), title);
                    if (key == hand_) d->AddRect(p, ui::GetItemRectMax(), IM_COL32(255, 60, 220, 255), 0, 0, 2);
                    if (ui::IsItemHovered()) ui::SetTooltip("%s %d tex %d (image %d)", kind_name(key.kind), key.cls, key.tex, image.index);
                    ui::PopID();
                }
            }
    }
    ui::EndChild();
    return ch;
}
} // namespace rac::look
