// tests/pad/choose_test.cpp: rac::pad::Chooser (choose.h) with made-up pads: Daino's case (an Xbox pad left on beside the
// DualSense), the choice by GUID across reconnections, two pads of one model, the split screen's dealing, listen and swaps,
// the saved text.
#include "check.h"
#include "rac/pad/choose.h"

using rac::pad::Choice;
using rac::pad::Chooser;
using rac::pad::Present;

namespace {
const char* kDs = "050000004c050000e60c000000810000";
const char* kXbox = "030000005e0400000b12000017050000";

Present pad(int handle, const char* guid, const char* name) {
    Present p;
    p.handle = handle;
    p.guid = guid;
    p.name = name;
    p.axes[4] = p.axes[5] = -1.0f;  // (the triggers released)
    return p;
}
Present press(Present p, int button = 0) {
    p.buttons[button] = true;
    return p;
}
bool has(const std::vector<int>& v, int h) {
    for (const int x : v)
        if (x == h) return true;
    return false;
}
}  // namespace

int main() {
    const Present xbox = pad(0, kXbox, "Xbox Controller");
    const Present ds = pad(1, kDs, "DualSense Wireless Controller");

    {  // Auto, one player: an idle Xbox pad does not hide the DualSense; the one pressed leads
        Chooser c;
        c.update({xbox, ds});
        CHECK(c.pads(1).empty());  // (two pads, neither used yet)
        c.update({xbox, press(ds)});
        CHECK(c.pads(1).size() == 1 && c.pads(1)[0] == 1);
        CHECK(c.lead(1) == 1);
        c.update({press(xbox), ds});
        CHECK(has(c.pads(1), 0) && has(c.pads(1), 1));  // (both used: merged)
        CHECK(c.lead(1) == 0);                          // (the last pressed)
    }
    {  // one pad alone: used at once
        Chooser c;
        c.update({ds});
        CHECK(c.pads(1).size() == 1 && c.lead(1) == 1);
    }
    {  // the DualSense chosen: the Xbox pad's presses are nobody's; the choice outlives a reconnection in another slot
        Chooser c;
        c.update({xbox, ds});
        Choice d = c.step(1, +1);  // Auto -> the first pad (Xbox)
        CHECK(d.kind == Choice::Kind::kPad && d.guid == kXbox);
        d = c.step(1, -1);  // Auto -> back: the last (DualSense)
        CHECK(d.guid == kDs);
        c.set_choice(1, d);
        c.update({press(xbox), ds});
        CHECK(c.pads(1).size() == 1 && c.pads(1)[0] == 1);
        CHECK(c.label(c.choice(1)) == "DualSense");
        c.update({press(xbox)});  // (the DualSense away: player 1 falls back to the rest)
        CHECK(!c.present(c.choice(1)));
        CHECK(c.pads(1).size() == 1 && c.pads(1)[0] == 0);
        CHECK(c.label(c.choice(1)) == "DualSense");  // (its name kept)
        Present back = ds;
        back.handle = 4;
        c.update({xbox, back});
        CHECK(c.pads(1).size() == 1 && c.pads(1)[0] == 4);
        // saved and read again
        Chooser k;
        k.load(c.save());
        CHECK(k.choice(1) == c.choice(1) && k.choice(1).name == "DualSense Wireless Controller");
        CHECK(k.choice(2).kind == Choice::Kind::kAuto);
    }
    {  // two DualSenses: told apart by their order; labels numbered
        Chooser c;
        const Present a = pad(0, kDs, "DualSense Wireless Controller"), b = pad(1, kDs, "DualSense Wireless Controller");
        c.update({a, b});
        const auto l = c.list();
        CHECK(l.size() == 2 && l[0].nth == 0 && l[1].nth == 1);
        CHECK(l[0].label == "DualSense" && l[1].label == "DualSense 2");
        Choice second = c.step(1, -1);
        CHECK(second.nth == 1);
        c.set_choice(1, second);
        c.update({press(a), b});  // (the first one's presses are nobody's)
        CHECK(c.pads(1).size() == 1 && c.pads(1)[0] == 1);
    }
    {  // split screen: Auto deals one pad each in connection order; a chosen pad is its player's alone
        Chooser c;
        c.set_players(2);
        const Present third = pad(2, kXbox, "Xbox Controller");
        c.update({xbox, ds, third});
        CHECK(c.pads(2).size() == 1 && c.pads(2)[0] == 0);  // (player 2: the first free)
        c.update({press(xbox), press(ds), press(third)});
        CHECK(!has(c.pads(1), 0) && has(c.pads(1), 1) && has(c.pads(1), 2));  // (player 1: the rest)
        Choice d;
        d.kind = Choice::Kind::kPad;
        d.guid = kDs;
        d.name = "DualSense Wireless Controller";
        c.set_choice(2, d);
        c.update({xbox, ds, third});
        CHECK(c.pads(2).size() == 1 && c.pads(2)[0] == 1);
        CHECK(!has(c.pads(1), 1));
        CHECK(c.list()[1].player == 2);
        // player 2's pad away: player 2 waits, player 1 does not take it
        c.update({xbox, third});
        CHECK(c.pads(2).empty());
    }
    {  // listen: the next press chooses; the press is muted until let go; a player that had the pad gets the old choice
        Chooser c;
        c.set_players(2);
        c.update({xbox, ds});
        Choice x;
        x.kind = Choice::Kind::kPad;
        x.guid = kXbox;
        c.set_choice(2, x);
        c.listen(1);
        c.update({press(xbox), ds});  // player 1 takes the Xbox pad: player 2 gets player 1's old Auto
        CHECK(c.listen_result() == 1);
        CHECK(c.choice(1).guid == kXbox);
        CHECK(c.choice(2).kind == Choice::Kind::kAuto);
        CHECK(c.muted(0) && c.pads(1).empty());
        c.update({press(xbox), ds});
        CHECK(c.muted(0));
        c.update({xbox, ds});
        CHECK(!c.muted(0) && c.pads(1).size() == 1 && c.pads(1)[0] == 0);
        CHECK(c.pads(2).size() == 1 && c.pads(2)[0] == 1);
        // a pad held as the listen starts counts only once pressed again; nothing within the time: 2
        c.listen(2, 3);
        c.update({press(xbox), press(ds)});  // (both newly pressed: the first in order, the Xbox)
        CHECK(c.listen_result() == 1 && c.choice(2).guid == kXbox && c.choice(1).kind == Choice::Kind::kAuto);
        c.update({xbox, ds});
        c.listen(1, 2);
        c.update({xbox, ds});
        c.update({xbox, ds});
        CHECK(c.listen_result() == 2 && c.listening() == 0);
    }
    {  // two pads of one model chosen by two players: the first unplugged and plugged in again goes back to its player
        // (Windows test of rac1 PR #204, 2026-12-16: the second became "the first", the reconnected one "the second", swapped)
        Chooser c;
        c.set_players(2);
        const Present a = pad(0, kXbox, "Xbox Controller"), b = pad(1, kXbox, "Xbox Controller");
        c.update({a, b});
        c.set_choice(1, c.step(1, +1));      // (Auto -> the first)
        c.set_choice(2, c.step(2, -1));      // (Auto -> the last: the second)
        CHECK(c.choice(1).nth == 0 && c.choice(2).nth == 1);
        c.update({b});  // (the first away: player 2 keeps the second, player 1 has nothing)
        CHECK(c.pads(2).size() == 1 && c.pads(2)[0] == 1);
        CHECK(c.pads(1).empty() && !c.present(c.choice(1)));
        Present back = a;
        back.handle = 2;
        c.update({b, back});
        CHECK(c.pads(1).size() == 1 && c.pads(1)[0] == 2);
        CHECK(c.pads(2).size() == 1 && c.pads(2)[0] == 1);
    }
    {  // Auto, two players: player 2's pad unplugged does not take player 1's; plugged in again it is player 2's
        Chooser c;
        c.set_players(2);
        const Present a = pad(0, kXbox, "Xbox Controller"), b = pad(1, kXbox, "Xbox Controller");
        c.update({a, b});
        CHECK(c.pads(2).size() == 1 && c.pads(2)[0] == 0);
        c.update({a, press(b)});
        CHECK(c.pads(1).size() == 1 && c.pads(1)[0] == 1);
        c.update({b});  // (player 2's away)
        CHECK(c.pads(2).empty());
        CHECK(c.pads(1).size() == 1 && c.pads(1)[0] == 1);
        c.update({press(b)});
        CHECK(c.pads(2).empty() && c.pads(1).size() == 1);
        c.update({b, a});  // (back, in the same slot)
        CHECK(c.pads(2).size() == 1 && c.pads(2)[0] == 0);
        CHECK(c.pads(1).size() == 1 && c.pads(1)[0] == 1);
    }
    {  // a stick resting off centre (a worn pad, a wheel's pedal) is no press
        Chooser c;
        Present worn = xbox;
        worn.axes[1] = 0.6f;
        c.update({worn, ds});
        c.update({worn, ds});
        CHECK(c.pads(1).empty());
    }
    CHECK(rac::pad::short_name("Sony Interactive Entertainment DualSense Edge Wireless Controller") == "DualSense Edge");
    CHECK(rac::pad::short_name("PS4 Controller") == "DualShock 4");
    CHECK(rac::pad::short_name("Some Very Long Generic USB Gamepad") == "Some Very Long");
    return finish("choose");
}
