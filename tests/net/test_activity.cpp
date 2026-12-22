#include <rac/core/player_activity.h>
#include "check.h"

int main() {
    rac::PlayerActivities<unsigned, 4> activities;
    const rac::PlayerId a{0}, b{1};
    const rac::ViewId left{0}, right{1};
    CHECK(activities.start(b, 5));
    CHECK(!activities.start(b, 6));
    CHECK(!activities.start(a, 5));
    CHECK(!activities.start(rac::PlayerId{4}, 7));
    CHECK(!activities.visible(5, left) && activities.visible(5, right));
    CHECK(activities.start(a, 6, rac::Audience::everyone));
    CHECK(activities.visible(6, left) && activities.visible(6, right));
    CHECK(activities.owner(6) == a);
    activities.release(b);
    CHECK(!activities.owner(5) && activities.owner(6) == a);
    CHECK(activities.start(b, 5));
    activities.clear();
    CHECK(!activities.current(a) && !activities.visible(5, right));
}
