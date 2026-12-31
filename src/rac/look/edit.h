#pragma once

#include <rac/look/look.h>

#include <deque>

namespace rac::look {

// Only the two game files are editable. A preview goes through the normal reader,
// including any read-only mod layers. Keep the two scopes independent even when
// the level hides a default for the same texture.
class Document {
public:
    void open(std::vector<File> level, std::vector<File> classes, std::vector<int> mobys);
    void reload();
    Look& lines() { return lines_; }
    const Look& preview() const { return preview_; }
    bool dirty() const;
    bool modified_by_mods() const;

    // After one UI frame of edits. Coalesce successive steps of a drag.
    void changed(bool continuing = false);
    bool can_undo() const { return !undo_.empty(); }
    void undo();
    bool save();
    std::string status;

private:
    struct Lists {
        std::vector<Light> lights;
        std::vector<Emit> emits;
        std::vector<Surface> surfaces;
    };
    void refresh();
    std::vector<File> level_, classes_;
    std::vector<int> mobys_;
    Look lines_, preview_;
    Lists last_;
    std::deque<Lists> undo_;
};
} // namespace rac::look
