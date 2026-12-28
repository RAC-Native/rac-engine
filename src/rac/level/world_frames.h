// rac/level/world_frames.h: the world's frames on their way from the game's thread to the one that draws. A frame may never be asked for
// (dropped before it is drawn), and the colours it changed and the ties it moved are needed by every later one: take() gives the changes of
// all the frames up to its own, and when too many wait, the whole table and every tie that ever moved once in their place.
#pragma once

#include <rac/level/gc_level.h>
#include <rac/scene/world_cull.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace rac::level {

struct WorldFrame {
    std::uint32_t id = 0;  // the game's, by which the drawing asks for it
    std::shared_ptr<const LevelModel> model;
    scene::View view;
    std::vector<std::uint8_t> zones;  // (view.zones' bytes)
    scene::DrawList list;
    ColourTable::Changes changes;
    std::vector<scene::Moved> moved;
    scene::Wind wind;  // the cull's wind, captured with this camera and draw list
};

class WorldFrames {
public:
    static constexpr std::size_t kMost = 8;
    struct Taken {
        WorldFrame frame;
        std::vector<ColourTable::Changes> before;  // of the frames that were not drawn, oldest first; then the frame's own
        std::vector<scene::Moved> moved;            // all of them, in their order: LevelDrawer::begin_frame's
        std::vector<scene::Relit> relit() const {
            std::vector<scene::Relit> all;
            for (const ColourTable::Changes& c : before) all.insert(all.end(), c.relit.begin(), c.relit.end());
            all.insert(all.end(), frame.changes.relit.begin(), frame.changes.relit.end());
            return all;
        }
    };
    // The game's: a frame, with what changed of `level`
    void put(WorldFrame f, GcLevel& level) {
        f.moved = level.take_moved();
        add(std::move(f), level.colours, &level);
    }
    // The same of a table alone: for a level whose ties never move
    void put(WorldFrame f, ColourTable& colours) { add(std::move(f), colours, nullptr); }
    // The drawing's, once for each frame. Nothing: it is not there (any more), and what waits goes with a later one
    std::optional<Taken> take(std::uint32_t id) {
        const std::lock_guard lock(mutex_);
        const auto at = std::find_if(waiting_.begin(), waiting_.end(), [&](const WorldFrame& f) { return f.id == id; });
        if (at == waiting_.end()) return std::nullopt;
        Taken t;
        for (auto i = waiting_.begin(); i != at; ++i) {
            t.before.push_back(std::move(i->changes));
            t.moved.insert(t.moved.end(), i->moved.begin(), i->moved.end());
        }
        t.frame = std::move(*at);
        t.moved.insert(t.moved.end(), t.frame.moved.begin(), t.frame.moved.end());
        if (!t.frame.zones.empty()) t.frame.view.zones = t.frame.zones;
        waiting_.erase(waiting_.begin(), at + 1);
        return t;
    }
    // Another level: what waits is the old one's
    void clear() {
        const std::lock_guard lock(mutex_);
        waiting_.clear();
    }

private:
    void add(WorldFrame f, ColourTable& colours, const GcLevel* level) {
        f.zones.assign(f.view.zones.begin(), f.view.zones.end());
        f.view.zones = {};
        f.changes = colours.take();
        const std::lock_guard lock(mutex_);
        if (waiting_.size() >= kMost) {  // (nobody draws: what waits is in the table too)
            waiting_.clear();
            f.changes = {};
            f.changes.rgba = colours.table();
            if (!f.changes.rgba.empty()) f.changes.relit.push_back({0, f.changes.rgba});
            if (level != nullptr) f.moved = level->all_moved();
        }
        waiting_.push_back(std::move(f));
    }
    std::mutex mutex_;
    std::deque<WorldFrame> waiting_;
};

}  // namespace rac::level
