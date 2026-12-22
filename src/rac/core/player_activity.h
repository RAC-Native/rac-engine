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

// Authority, input capture and presentation are separate questions. Even a
// scene shown to every player has exactly one actor for script effects.
struct PlayerFocus {
    PlayerId actor;
    Audience audience;

    constexpr bool controls(PlayerId player) const { return player == actor; }
    constexpr bool watches(PlayerId player) const { return audience == Audience::everyone || controls(player); }
    constexpr bool visible(ViewId view) const { return watches(player_of(view)); }
};

// For media that run alongside the world. The game serializes these four
// fields with its focus. Only a fresh press from the actor requests a skip.
// Feed one synchronized sample per player per tick, independent of decoding.
struct SceneClock {
    uint32_t frames = 0;
    uint32_t elapsed = 0;
    bool start_was = true;
    bool skip = false;

    bool input(PlayerFocus focus, PlayerId player, bool pressed) {
        if (!focus.controls(player) || skip) return false;
        skip = pressed && !start_was;
        start_was = pressed;
        return skip;
    }

    bool advance() {
        if (skip || elapsed >= frames) return false;
        ++elapsed;
        return true;
    }
};

// A shared trigger may touch several actors on the same tick. Sample all
// candidates before the first effect moves anyone. Visit hits in player
// order, independent of object iteration order and local cameras. The caller
// runs shared work (animation, sound clocks, switches) outside the callbacks.
template<std::size_t Players, class Test, class Apply>
bool for_each_contact(Test test, Apply apply) {
    static_assert(Players > 0 && Players <= 256);
    std::array<bool, Players> hits{};
    for (std::size_t i = 0; i < Players; ++i) hits[i] = test(static_cast<PlayerId>(i));
    bool any = false;
    for (std::size_t i = 0; i < Players; ++i) {
        if (!hits[i]) continue;
        apply(static_cast<PlayerId>(i));
        any = true;
    }
    return any;
}

template<class Entity, std::size_t Players>
class PlayerActivities {
public:
    struct Activity {
        Entity entity;
        Audience audience;

        bool visible(PlayerId actor, ViewId view) const {
            return PlayerFocus{actor, audience}.visible(view);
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
    // Continue an interaction on another entity, e.g. the receiving end
    // of a transporter. Never free the old end if the new one is busy.
    bool retarget(PlayerId actor, Entity source, Entity destination) {
        const auto* active = current(actor);
        if (!active || !(active->entity == source) || owner(destination)) return false;
        current_[index(actor)]->entity = destination;
        return true;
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
