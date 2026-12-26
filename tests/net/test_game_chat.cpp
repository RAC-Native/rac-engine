// rac/ui/game_chat.h: where the game's picture, the menus and the tiles are, in each layout and shape of window; the choices a pad
// or a mouse reaches; what is chosen done with a session's screens; the settings line.
#include <rac/ui/game_chat.h>

#include <chrono>
#include <cmath>
#include <memory>
#include <thread>

#include "check.h"

using namespace rac::ui::mp;
using namespace rac::net;

namespace {
bool near(float a, float b) { return std::abs(a - b) < 0.6f; }
bool inside(const Box& a, const Box& b) { return a.x >= b.x - 0.1f && a.y >= b.y - 0.1f && a.x + a.w <= b.x + b.w + 0.1f && a.y + a.h <= b.y + b.h + 0.1f; }
bool apart(const Box& a, const Box& b) { return a.x + a.w <= b.x + 0.1f || b.x + b.w <= a.x + 0.1f || a.y + a.h <= b.y + 0.1f || b.y + b.h <= a.y + 0.1f; }

// two or more machines, in this process
struct Room {
    struct Machine {
        std::unique_ptr<Session> session;
        std::shared_ptr<ScreenFeed> feed = std::make_shared<ScreenFeed>();
        std::unique_ptr<ScreenShare> share;
        GameChat chat;
    };
    LoopbackNetwork net{5};
    uint64_t now = 1'000'000;
    std::vector<std::unique_ptr<Machine>> m;
    std::vector<uint8_t> px = std::vector<uint8_t>(640 * 360 * 4, 90);
    float width = 448 * 16.0f / 9;

    explicit Room(int n) {
        for (int i = 0; i < n; ++i) {
            SessionConfig c;
            c.endpoint.hello.game_id = 4;
            c.endpoint.hello.build = "chat-test";
            c.endpoint.hello.capabilities = {{kCapabilityScreen, 1, false}};
            c.endpoint.seed = 1 + static_cast<uint64_t>(i);
            c.local_names = {"p" + std::to_string(i)};
            c.max_players = 4;
            auto x = std::make_unique<Machine>();
            x->session = i == 0 ? Session::host(net.create(), c) : Session::join(net.create(), c, m[0]->session->endpoint().transport().local_address(), now);
            x->share = std::make_unique<ScreenShare>(*x->session, x->feed);
            m.push_back(std::move(x));
        }
        run(90);
    }
    std::vector<ChatPerson> people(size_t of) const {
        std::vector<ChatPerson> v;
        for (size_t i = 0; i < m.size(); ++i) {
            ChatPerson p;
            p.member = m[i]->session->member(), p.colour = static_cast<int>(i), p.name = "p" + std::to_string(i);
            p.self = i == of, p.host = i == 0, p.removable = of == 0 && i != 0;
            if (p.member != kNoMember) v.push_back(p);
        }
        return v;
    }
    void run(int frames) {
        for (int i = 0; i < frames; ++i) {
            now += 16'667;
            net.set_time(now);
            for (auto& x : m)
                if (x->feed->claim(now)) x->feed->give(px.data(), 640, 360, 640 * 4, now);
            for (auto& x : m)
                while (x->share->coding()) std::this_thread::sleep_for(std::chrono::microseconds(100));
            for (size_t k = 0; k < m.size(); ++k) {
                Machine& x = *m[k];
                x.session->update(now);
                SessionEvent e;
                while (x.session->poll(e)) x.share->on_event(e);
                x.share->update(now);
                x.chat.update(people(k), x.share.get(), now);
                x.chat.lay(width, 448, 1080, 16.0f / 9, x.feed.get());
            }
        }
    }
    GameChat& chat(size_t i) { return m[i]->chat; }
    const ChatTile& tile(size_t of, size_t who) {
        for (const ChatTile& t : chat(of).view().tiles)
            if (t.who.member == m[who]->session->member()) return t;
        std::abort();
    }
};

// a session's people without one
std::vector<ChatPerson> crowd(int n) {
    std::vector<ChatPerson> v;
    for (int i = 0; i < n; ++i) {
        ChatPerson p;
        p.member = static_cast<uint8_t>(i), p.colour = i, p.name = "p" + std::to_string(i), p.self = i == 1;
        v.push_back(p);
    }
    return v;
}

void test_places() {
    for (const float aspect : {4.0f / 3, 16.0f / 10, 16.0f / 9, 21.0f / 9, 32.0f / 9})
        for (const ChatSide side : {ChatSide::kBottom, ChatSide::kRight, ChatSide::kLeft})
            for (const ChatLayout layout : {ChatLayout::kBeside, ChatLayout::kOver, ChatLayout::kHidden})
                for (int n = 1; n <= 4; ++n) {
                    GameChat c;
                    GameChat::Settings s;
                    s.side = side, s.layout = layout;
                    c.set(s);
                    uint64_t now = 1'000'000;
                    const float w = 448 * aspect;
                    c.update(crowd(n), nullptr, now);
                    c.lay(w, 448, 1080, aspect);
                    // nobody's screen and no menu: the game alone
                    CHECK(c.view().session && near(c.view().game.w, w) && near(c.view().game.h, 448) && c.view().strip.w == 0);
                    CHECK(c.view().tiles.size() == static_cast<size_t>(n) && (n < 2 || c.view().tiles[0].who.self));
                    c.open(true);
                    for (int i = 0; i < 30; ++i) {
                        c.update(crowd(n), nullptr, now += 16'667);
                        c.lay(w, 448, 1080, aspect);
                        CHECK(near(c.view().game.w / c.view().game.h, aspect));  // never out of shape
                    }
                    const ChatView& v = c.view();
                    CHECK(v.shown == 1 && v.strip.w > 0);
                    CHECK(inside(v.strip, v.canvas) && inside(v.page, v.canvas) && inside(v.game, v.canvas) && apart(v.strip, v.page));
                    CHECK(layout == ChatLayout::kBeside ? apart(v.game, v.strip) && v.game.w < w && !v.over : near(v.game.w, w) && v.over);
                    for (size_t i = 0; i < v.tiles.size(); ++i) {
                        CHECK(inside(v.tiles[i].box, v.strip) && inside(v.tiles[i].picture, v.tiles[i].box) && v.tiles[i].box.h > 30);
                        for (size_t k = 0; k < i; ++k) CHECK(apart(v.tiles[i].box, v.tiles[k].box));
                    }
                    c.open(false);
                    for (int i = 0; i < 30; ++i) c.update(crowd(n), nullptr, now += 16'667), c.lay(w, 448, 1080, aspect);
                    CHECK(near(c.view().game.w, w) && c.view().strip.w == 0);
                }
    // a 4:3 menu beside a column on a 16:9 window stays as large as it was
    GameChat c;
    GameChat::Settings s;
    s.side = ChatSide::kRight;
    c.set(s);
    c.update(crowd(2), nullptr, 1), c.open(true);
    c.update(crowd(2), nullptr, 1'000'001), c.lay(448 * 16.0f / 9, 448, 1080, 16.0f / 9);
    CHECK(c.view().page.h == 448 && c.view().page.w >= 448 * 4.0f / 3);
    // beside a page of the game's, with no menu of its own open
    c.open(false), c.accompany(true);
    c.update(crowd(2), nullptr, 1'100'001), c.lay(448 * 16.0f / 9, 448, 1080, 16.0f / 9);
    CHECK(!c.is_open() && c.view().shown == 1 && c.view().strip.w > 0);
    // everybody gone
    c.update({}, nullptr, 2'000'001);
    c.lay(796, 448, 1080, 16.0f / 9);
    CHECK(!c.view().session && !c.is_open() && near(c.view().game.w, 796));
    c.open(true);
    CHECK(!c.is_open());
}

void test_choices() {
    GameChat c;
    c.update(crowd(3), nullptr, 1);
    c.open(true);
    // no screens to share: the layout and the written chat are still there
    CHECK(c.bar().size() == 3 && c.focus().act == ChatAct::kLayout);
    c.press();
    CHECK(c.settings_now().layout == ChatLayout::kOver);
    c.press(-1);
    CHECK(c.settings_now().layout == ChatLayout::kBeside);
    c.move(-1, 0);
    CHECK(c.focus().act == ChatAct::kText);
    const auto game = c.press();
    CHECK(game && game->act == ChatAct::kText);
    c.focus({ChatAct::kWatch, 0});  // (nothing of theirs to watch)
    CHECK(c.focus().act == ChatAct::kText);
    CHECK(!c.act({ChatAct::kWatch, 0}) && !c.act({ChatAct::kShare, kNoMember}) && !c.act({ChatAct::kLarge, 200}));
    CHECK(c.large() == -1);
    // what somebody says is on their tile for a while
    c.say(0, "hello", 1'000'000);
    c.say(9, "nobody", 1'000'000);
    c.update(crowd(3), nullptr, 1'500'000);
    CHECK(c.view().tiles[1].said == "hello" && c.view().tiles[1].said_opacity == 1);
    c.update(crowd(3), nullptr, 6'700'000);
    CHECK(c.view().tiles[1].said_opacity > 0.1f && c.view().tiles[1].said_opacity < 0.5f);
    c.update(crowd(3), nullptr, 7'100'000);
    CHECK(c.view().tiles[1].said.empty());
}

void test_settings() {
    GameChat c;
    CHECK(!c.settings_changed());
    GameChat::Settings s;
    s.layout = ChatLayout::kOver, s.side = ChatSide::kLeft, s.size = 31, s.watch_all = true;
    s.share = ScreenQuality::kBest, s.smooth = true, s.watch = ScreenQuality::kSaver, s.upload_kbps = 4000;
    c.set(s);
    CHECK(c.settings_changed() && !c.settings_changed());
    GameChat d;
    d.set_settings(c.settings());
    CHECK(d.settings_now() == s && !d.settings_changed());
    // another version's words, and nonsense
    d.set_settings("layout=round side=right new=1 size=9000 = x= watch= upload=-4 share=better  ");
    CHECK(d.settings_now().layout == ChatLayout::kOver && d.settings_now().side == ChatSide::kRight && d.settings_now().size == GameChat::kLargest);
    CHECK(d.settings_now().upload_kbps == 4000 && d.settings_now().share == ScreenQuality::kAuto);
}

void test_session() {
    Room r(3);
    CHECK(r.chat(0).view().available && r.chat(1).view().available && r.chat(1).view().tiles.size() == 3);
    // (not Automatic for who shares: that one follows the machine's own speed)
    GameChat::Settings s = r.chat(1).settings_now();
    s.share = ScreenQuality::kBest;
    r.chat(1).set(s);
    // one shares: the others are told once, and nothing opens by itself
    r.chat(1).open(true);
    CHECK(r.chat(1).focus().act == ChatAct::kShare);
    r.chat(1).press();
    CHECK(r.tile(1, 1).shares);
    r.chat(1).open(false);
    r.run(60);
    std::string who;
    CHECK(r.chat(2).take_news(who) && who == "p1" && !r.chat(2).take_news(who) && !r.chat(1).take_news(who));
    CHECK(r.tile(2, 1).shares && !r.tile(2, 1).watched && r.chat(2).view().strip.w == 0);
    // the menu is on that screen already
    r.chat(2).open(true);
    CHECK(r.chat(2).focus().act == ChatAct::kWatch);
    r.chat(2).press();
    r.chat(2).open(false);
    r.run(150);
    CHECK(r.tile(2, 1).watched && r.tile(2, 1).box.w > 0 && r.m[2]->feed->picture(r.tile(2, 1).who.member) != nullptr);
    CHECK(r.tile(1, 1).watchers == 1 && r.tile(1, 1).flow.kbps > 0 && r.tile(2, 1).flow.w > 0);
    CHECK(r.chat(2).view().game.w < r.width - 50);
    // a small tile asks for a small picture by itself; large, for a larger one
    CHECK(r.tile(2, 1).flow.quality == ScreenQuality::kLow);
    r.chat(2).act({ChatAct::kLarge, r.tile(2, 1).who.member});
    r.run(150);
    CHECK(r.tile(2, 1).large && r.tile(2, 1).box.h > 300 && r.tile(2, 2).game && inside(r.chat(2).view().game, r.tile(2, 2).box));
    CHECK(r.tile(2, 1).flow.quality == ScreenQuality::kBest);
    // its own quality, then as the others' again
    const uint8_t m1 = r.tile(2, 1).who.member;
    r.chat(2).act({ChatAct::kQuality, m1}, 2);
    CHECK(r.tile(2, 1).takes == ScreenQuality::kSaver);
    r.run(150);
    CHECK(r.tile(2, 1).flow.quality == ScreenQuality::kSaver && r.m[2]->share->watched_as(m1) == ScreenQuality::kSaver);
    r.chat(2).act({ChatAct::kQuality, m1}, -2);
    r.run(2);
    CHECK(!r.m[2]->share->watched_as(m1) && !r.tile(2, 1).takes);
    // who shares gives less
    s = r.chat(1).settings_now();
    s.share = ScreenQuality::kLow;
    r.chat(1).set(s);
    r.run(150);
    CHECK(r.tile(2, 1).flow.quality == ScreenQuality::kLow && r.tile(2, 1).gives == ScreenQuality::kLow);
    // the windows over the game, and one closed by its cross
    s = r.chat(2).settings_now();
    s.layout = ChatLayout::kOver;
    r.chat(2).set(s);
    r.chat(2).act({ChatAct::kLarge, m1});
    r.run(30);
    CHECK(r.chat(2).view().over && near(r.chat(2).view().game.w, r.width) && r.chat(2).windows().is_open(m1) && r.tile(2, 1).box.w > 0 && r.chat(2).view().windows);
    float x = 0, y = 0;
    r.chat(2).windows().cross(r.chat(2).windows().all()[0], x, y);
    r.chat(2).windows().mouse(x, y, true), r.chat(2).windows().mouse(x, y, false);
    r.run(30);
    CHECK(!r.tile(2, 1).watched && r.chat(2).windows().all().empty() && r.tile(1, 1).watchers == 0);
    // watched by itself, unless put away, until it is shared anew
    s.watch_all = true;
    r.chat(2).set(s);
    r.run(30);
    CHECK(!r.tile(2, 1).watched);
    r.chat(1).act({ChatAct::kShare, kNoMember});
    r.run(30);
    CHECK(!r.tile(2, 1).shares);
    r.chat(1).act({ChatAct::kShare, kNoMember});
    r.run(30);
    CHECK(r.tile(2, 1).shares && r.tile(2, 1).watched);
    // it stops while it is large: the game has its place back
    r.chat(2).act({ChatAct::kLarge, m1});
    r.run(20);
    CHECK(r.chat(2).large() == m1);
    r.chat(1).act({ChatAct::kShare, kNoMember});
    r.run(60);
    CHECK(r.chat(2).large() == -1 && near(r.chat(2).view().game.w, r.width) && !r.tile(2, 2).game);
}
}  // namespace

int main() {
    test_places();
    test_choices();
    test_settings();
    test_session();
    return finish("game_chat");
}
