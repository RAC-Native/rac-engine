#include <rac/core/invitation.h>
#include <rac/core/respawn.h>
#include <rac/core/player_activity.h>
#include "check.h"

int main() {
    rac::RespawnTrail<int, 3> trail;
    auto d = [](int x, int y) { return (x-y)*(x-y); };
    auto step = [&](int x) { trail.sample(true, x, 2, 2, d); };
    step(1);
    trail.sample(false, 40, 2, 2, d);
    step(2);
    CHECK(!trail.count);
    step(3);
    step(4);
    CHECK(trail.count == 1 && trail.ground[0] == 3);
    step(8);
    step(12);
    step(16);
    CHECK(trail.count == 3 && trail.ground[2] == 8);
    CHECK(trail.nearest(10, d, [](int) { return true; }) == 12);
    CHECK(trail.nearest(10, d, [](int x) { return x != 12; }) == 8);
    CHECK(!trail.nearest(10, d, [](int) { return false; }));
    rac::PlayerActivities<unsigned, 4> activities;
    const rac::PlayerId a{0}, b{1};
    const rac::PlayerId c{2}, late{3};
    auto invite = rac::Invitation::open(b, 7, 3);
    CHECK(invite.participates(b) && invite.pending(a) && invite.pending(c));
    CHECK(!invite.answer(late, true) && !invite.answer(b, false));
    CHECK(invite.answer(a, true) && !invite.answer(a, false));
    CHECK(invite.answer(c, false) && !invite.remaining && invite.joined == 3);
    invite.remove(b);
    CHECK(invite.joined == 1);
    invite = rac::Invitation::open(a, 7, 2);
    invite.remove(b);
    CHECK(!invite.answer(b, true));
    invite.advance();
    CHECK(invite.pending(c));
    invite.advance();
    CHECK(!invite.answer(c, true) && invite.joined == 1);
    CHECK(!rac::Invitation::open(b, 1, 10).joined);
    CHECK(!rac::Invitation::open(a, 1, 10).remaining);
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
