#include <rac/look/edit.h>

#include <algorithm>
#include <cfenv>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>

namespace rac::look {
namespace {
namespace fs = std::filesystem;
struct Nearest {
    int was = std::fegetround();
    Nearest() { std::fesetround(FE_TONEAREST); }
    ~Nearest() { std::fesetround(was); }
};

// Leave a failed write out of the reader's way. Never replace a file changed
// since opening the editor, or follow a link when writing the backup.
bool replace(const fs::path& path, const std::string& bytes) {
    auto tmp = path;
    tmp += ".tmp";
    std::error_code ec;
    if (fs::symlink_status(tmp, ec).type() != fs::file_type::not_found) return false;
    std::ofstream out(tmp, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (out) {
        fs::rename(tmp, path, ec);
        if (!ec) return true;
    }
    fs::remove(tmp, ec);
    return false;
}
bool unchanged(const File& file, const Look::Layer& original) {
    if (*file.text == original.bytes) return true;
    std::error_code ec;
    fs::path path(file.path);
    const auto type = fs::symlink_status(path, ec).type();
    if (!original.exists) return type == fs::file_type::not_found;
    if (type != fs::file_type::regular) return false;
    std::ifstream in(path, std::ios::binary);
    return in && std::string(std::istreambuf_iterator<char>(in), {}) == original.bytes;
}

bool write(const File& file, const Look::Layer& original) {
    if (*file.text == original.bytes) return true;
    const fs::path path(file.path);
    std::error_code ec;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
    if (ec) return false;
    if (original.exists) {
        auto backup = path;
        backup += ".bak";
        if (!replace(backup, original.bytes)) return false;
    }
    return replace(path, *file.text);
}
} // namespace

void Document::open(std::vector<File> level, std::vector<File> classes, std::vector<int> mobys) {
    level_ = std::move(level);
    classes_ = std::move(classes);
    mobys_ = std::move(mobys);
    std::sort(mobys_.begin(), mobys_.end());
    reload();
}

void Document::reload() {
    Nearest nearest;
    level_.front().text.reset();
    classes_.front().text.reset();
    lines_ = {};
    lines_.read({level_.front()}, {classes_.front()});
    // Apply even defaults hidden here. Only preview() resolves precedence.
    auto emits = std::exchange(lines_.emits, {});
    auto surfaces = std::exchange(lines_.surfaces, {});
    lines_.apply_classes(mobys_);
    lines_.emits.insert(lines_.emits.begin(), emits.begin(), emits.end());
    lines_.surfaces.insert(lines_.surfaces.begin(), surfaces.begin(), surfaces.end());
    undo_.clear();
    refresh();
}

void Document::refresh() {
    Nearest nearest;
    last_ = {lines_.lights, lines_.emits, lines_.surfaces};
    level_.front().text = lines_.edited_text(false);
    classes_.front().text = lines_.edited_text(true);
    preview_ = {};
    preview_.read(level_, classes_);
    preview_.apply_classes(mobys_);
    status.clear();
}

bool Document::modified_by_mods() const {
    auto active = [](const auto& layers) {
        return std::any_of(layers.begin() + 1, layers.end(), [](const auto& l) { return !l.bytes.empty(); });
    };
    return active(preview_.level_layers()) || active(preview_.classes_layers());
}

bool Document::dirty() const {
    return *level_.front().text != lines_.level_layers().front().bytes || *classes_.front().text != lines_.classes_layers().front().bytes;
}

void Document::changed(bool continuing) {
    if (!continuing || undo_.empty()) undo_.push_back(std::move(last_));
    if (undo_.size() > 32) undo_.pop_front();
    refresh();
}

void Document::undo() {
    if (undo_.empty()) return;
    lines_.lights = std::move(undo_.back().lights);
    lines_.emits = std::move(undo_.back().emits);
    lines_.surfaces = std::move(undo_.back().surfaces);
    undo_.pop_back();
    refresh();
}

bool Document::save() {
    // Check both destinations before changing either.
    for (bool global : {false, true}) {
        const auto& file = (global ? classes_ : level_).front();
        const auto& original = (global ? lines_.classes_layers() : lines_.level_layers()).front();
        if (!unchanged(file, original)) {
            status = "File changed on disk: " + file.path;
            return false;
        }
    }
    for (bool global : {false, true}) {
        auto& file = (global ? classes_ : level_).front();
        const auto& original = (global ? lines_.classes_layers() : lines_.level_layers()).front();
        if (!write(file, original)) {
            status = "Write failed: " + file.path;
            return false;
        }
    }
    reload();
    status = "Saved";
    return true;
}
} // namespace rac::look
