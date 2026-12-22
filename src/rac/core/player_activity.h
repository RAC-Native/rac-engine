#pragma once

#include <rac/core/views.h>

#include <array>
#include <optional>

namespace rac {

// An exclusive interaction (pilot, teleporter, controlled gadget). The game
// provides stable entity handles and decides when the activity begins/ends.
// Simulation queries owner(), presentation queries visible(). Observing a
// shared scene never gives spectators control of the actor.
enum class Audience { owner, everyone };

template<class Entity, std::size_t Players>
class PlayerActivities {
public:
    struct Activity {
        Entity entity;
        Audience audience;

        bool visible(PlayerId actor, ViewId view) const {
            return audience == Audience::everyone || actor == player_of(view);
        }
    };

    bool start(PlayerId actor, Entity entity, Audience audience = Audience::owner) {
        if (index(actor) >= Players || current_[index(actor)] || owner(entity)) return false;
        current_[index(actor)] = Activity{entity, audience};
        return true;
    }
    const Activity* current(PlayerId actor) const {
        if (index(actor) >= Players) return nullptr;
        const auto& action = current_[index(actor)];
        return action ? &*action : nullptr;
    }
    std::optional<PlayerId> owner(Entity entity) const {
        for (std::size_t i = 0; i < Players; ++i)
            if (current_[i] && current_[i]->entity == entity) return static_cast<PlayerId>(i);
        return std::nullopt;
    }
    bool visible(Entity entity, ViewId view) const {
        auto actor = owner(entity);
        return actor && current(*actor)->visible(*actor, view);
    }
    void release(PlayerId actor) {
        if (index(actor) < Players) current_[index(actor)].reset();
    }
    void clear() { current_ = {}; }

private:
    static_assert(Players > 0 && Players <= 256);
    std::array<std::optional<Activity>, Players> current_{};
};

}  // namespace rac
