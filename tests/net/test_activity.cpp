#include <rac/core/player_activity.h>
#include "check.h"

int main() {
    rac::PlayerActivities<unsigned, 4> activities;
    const rac::PlayerId a{0}, b{1};
    const rac::ViewId left{0}, right{1};
    const rac::PlayerFocus story{b, rac::Audience::everyone};
    CHECK(story.visible(left) && story.visible(right));
    CHECK(!story.controls(a) && story.controls(b));
    // Moving the first passenger may change the live trigger while
    // processing the tick. Both original contacts must still be applied.
    bool inside[] = {true, false, true, false};
    unsigned hits = 0;
    CHECK(rac::for_each_contact<4>(
        [&](rac::PlayerId id) { return inside[rac::index(id)]; },
        [&](rac::PlayerId id) {
            hits = hits * 10 + unsigned(rac::index(id) + 1);
            inside[1] = true;
            inside[2] = false;
        }));
    CHECK(hits == 13);
    CHECK(!rac::for_each_contact<4>([](rac::PlayerId) { return false; }, [&](rac::PlayerId) { ++hits; }));
    CHECK(hits == 13);
    rac::SceneClock clock{3};
    CHECK(!clock.input(story, b, true) && clock.advance());
    CHECK(!clock.input(story, b, false) && clock.advance());
    auto restored = clock;
    CHECK(!clock.input(story, a, true) && clock.advance() && !clock.advance());
    CHECK(restored.input(story, b, true) && !restored.advance());
    CHECK(!restored.input(story, b, true));
    CHECK(activities.start(b, 5));
    CHECK(!activities.start(b, 6));
    CHECK(!activities.start(a, 5));
    CHECK(!activities.start(rac::PlayerId{4}, 7));
    CHECK(!activities.visible(5, left) && activities.visible(5, right));
    CHECK(activities.start(a, 6, rac::Audience::everyone));
    CHECK(activities.visible(6, left) && activities.visible(6, right));
    CHECK(activities.owner(6) == a);
    CHECK(!activities.retarget(b, 5, 6) && activities.owner(5) == b);
    CHECK(!activities.retarget(a, 5, 7));
    CHECK(activities.retarget(b, 5, 7));
    CHECK(!activities.owner(5) && activities.visible(7, right) && !activities.visible(7, left));
    activities.release(b);
    CHECK(!activities.owner(7));
    CHECK(!activities.owner(5) && activities.owner(6) == a);
    CHECK(activities.start(b, 5));
    activities.clear();
    CHECK(!activities.current(a) && !activities.visible(5, right));
}
