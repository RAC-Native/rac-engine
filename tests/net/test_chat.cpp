// rac/net/chat.h: the members' text chat. Four machines over a bad simulated network have the same lines in the same order; a
// member that joins later gets the last twenty, once each; a text is made safe whoever sent it; a member that floods is cut; one
// without engine.chat gets nothing and the rest goes on. ChatBox: typing, the keys kept from the game, the fading.
#include <rac/net/chat.h>

#include <array>
#include <memory>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;

struct World {
    struct Machine {
        std::unique_ptr<Session> session;
        std::unique_ptr<Chat> chat;
    };
    LoopbackNetwork net{91};
    uint64_t now = 1'000'000;
    std::vector<Machine> m;

    SessionConfig config(const std::string& name, bool chat) {
        SessionConfig c;
        c.endpoint.hello.game_id = 4;
        c.endpoint.hello.build = "chat-test";
        c.endpoint.hello.capabilities = {{kCapabilityLockstep, 1, true}};
        if (chat) c.endpoint.hello.capabilities.push_back({kCapabilityChat, 1, false});
        c.endpoint.seed = 1 + m.size();
        c.local_names = {name};
        c.drop_in = true;
        c.max_players = 6;
        return c;
    }
    void add(const std::string& name, bool chat = true) {
        SessionConfig c = config(name, chat);
        Machine x;
        if (m.empty()) x.session = Session::host(net.create(), c);
        else x.session = Session::join(net.create(), c, m[0].session->endpoint().transport().local_address(), now);
        if (chat) x.chat = std::make_unique<Chat>(*x.session);
        m.push_back(std::move(x));
    }
    void run(int frames) {
        for (int i = 0; i < frames; ++i) {
            now += kStep;
            net.set_time(now);
            for (Machine& x : m) {
                x.session->update(now);
                SessionEvent e;
                while (x.session->poll(e)) {
                    const bool own = e.kind == SessionEvent::Kind::kMessage && e.type >= kFirstChatMessageType && e.type <= kLastChatMessageType;
                    if (x.chat) CHECK(x.chat->on_event(e) == own);
                    else CHECK(!own);
                }
                if (x.chat) x.chat->update(now);
            }
        }
    }
};

void test_lines() {
    World w;
    LinkConditions bad;
    bad.latency_us = 40'000, bad.jitter_us = 30'000, bad.loss = 0.1;
    w.net.set_conditions(bad);
    for (const char* n : {"Ratchet", "Clank", "Qwark", "Drek"}) w.add(n);
    w.run(200);
    for (int i = 0; i < 12; ++i) {
        CHECK(w.m[static_cast<size_t>(i) % 4].chat->say("line " + std::to_string(i)));
        w.run(i % 3 == 0 ? 0 : 20);
    }
    w.run(300);
    const auto& first = w.m[0].chat->lines();
    CHECK(first.size() == 12);
    for (auto& x : w.m) {
        CHECK(x.chat->lines().size() == first.size());
        for (size_t i = 0; i < first.size() && i < x.chat->lines().size(); ++i) {
            const ChatLine& a = first[i];
            const ChatLine& b = x.chat->lines()[i];
            CHECK(a.number == i + 1 && b.number == a.number && b.member == a.member && b.name == a.name && b.text == a.text);
        }
    }
    CHECK(first[0].name == "Ratchet" && first[0].text == "line 0");

    for (int i = 0; i < 20; ++i) CHECK(w.m[0].chat->say("more " + std::to_string(i)));
    w.add("Helga");  // (later: the last twenty, and what is said meanwhile, once each)
    w.run(30);
    CHECK(w.m[0].chat->say("welcome"));
    w.run(300);
    const auto& late = w.m[4].chat->lines();
    CHECK(late.size() == kChatKept && late.back().text == "welcome" && late.front().text == "more 1");
    for (size_t i = 1; i < late.size(); ++i) CHECK(late[i].number == late[i - 1].number + 1);
}

void test_flood_and_without() {
    World w;
    w.add("Ratchet");
    w.add("Clank");
    w.add("Old", false);
    w.run(100);
    for (int i = 0; i < 30; ++i) w.m[1].chat->say("x" + std::to_string(i));
    w.run(30);
    CHECK(w.m[0].chat->lines().size() == 5 && w.m[0].chat->stats().dropped == 25);
    w.run(180);  // (three seconds: three more)
    for (int i = 0; i < 9; ++i) w.m[1].chat->say("y" + std::to_string(i));
    w.run(30);
    CHECK(w.m[0].chat->lines().size() == 8);
    CHECK(!w.m[1].chat->say(" \t ") && w.m[2].session->member() != kNoMember);
    // a guest's word is not the host's: a line, or an answer, from one is refused; so is a short message
    const uint8_t junk[3] = {9, 0, 1};
    w.m[1].session->send(kHostMember, Channel::kReliable, 33, junk, sizeof junk);
    w.m[1].session->send(kHostMember, Channel::kReliable, 32, junk, sizeof junk);
    w.m[0].session->send(1, Channel::kReliable, 33, junk, sizeof junk);
    w.run(30);
    CHECK(w.m[0].chat->stats().refused == 2 && w.m[1].chat->stats().refused == 1 && w.m[0].chat->lines().size() == 8);
}

// the lines kept, asked for again and again: the first ask answered at once, then one a second
void test_asks() {
    World w;
    w.add("Ratchet");
    w.add("Clank");
    w.run(100);
    for (int i = 0; i < 25; ++i) w.m[0].chat->say("line " + std::to_string(i));
    w.run(120);
    const uint64_t before = w.net.sent();
    for (int s = 0; s < 3; ++s) {
        for (int i = 0; i < 1000; ++i) w.m[1].session->send(kHostMember, Channel::kReliable, 34, nullptr, 0);
        w.run(60);
    }
    CHECK(w.net.sent() - before < 1500);
    CHECK(w.m[1].chat->lines().size() == kChatKept && w.m[0].chat->say("still here"));
    w.run(30);
    CHECK(w.m[1].chat->lines().back().text == "still here");
}

void test_text() {
    CHECK(chat_text("  ciao \n") == "ciao" && chat_text("a\nb\x01\x7f") == "a b" && chat_text("\x1b[31mred") == "[31mred");
    CHECK(chat_text("perch\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80") == "perch\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80");
    CHECK(chat_text("a\xc3(\xff\xed\xa0\x80\xc0\x80z") == "a(z" && chat_text("x\xe2\x80\xaey") == "xy");
    CHECK(chat_text(std::string(500, 'a')).size() == kMaxChatText && chat_text("aa\xc3\xa9", 3) == "aa");
}

void test_box() {
    ChatBox b;
    std::array<bool, 8> k{};
    constexpr size_t kT = 1, kW = 2, kEnter = 3;
    auto frame = [&](std::initializer_list<size_t> down, bool may = true) {
        k = {};
        for (size_t i : down) k[i] = true;
        b.keys(k.data(), k.size(), k[kT], may);
    };
    CHECK(b.visible(5) == 0.0f);
    frame({kT, kW}, false);
    CHECK(!b.typing() && k[kW]);  // (not now: and held, it does not open later)
    frame({kT}, true);
    CHECK(!b.typing());
    frame({kW});
    frame({kT, kW});
    CHECK(b.typing() && !k[kT] && !k[kW] && b.visible(5) == 1.0f);
    b.type('t', true);  // (the key that opened it, held)
    b.type('h');
    b.type(0xe8);
    frame({});
    b.type('i', false), b.type('i', true), b.type(7), b.type('%'), b.type(' ');
    CHECK(b.text() == "h\xc3\xa8ii% ");
    b.erase(), b.erase(), b.erase(), b.erase(), b.erase();
    CHECK(b.text() == "h");
    b.paste("ey\nyou");
    frame({kT});  // (a letter as any other now)
    CHECK(b.typing() && b.take() == "hey you" && !b.typing());
    frame({kEnter, kW});
    CHECK(!k[kEnter] && !k[kW]);
    frame({kEnter});
    CHECK(!k[kEnter]);
    frame({kEnter, kW});  // (W let go and pressed again: the game's; Enter still the one that sent)
    CHECK(!k[kEnter] && k[kW]);
    frame({});
    frame({kEnter});
    CHECK(k[kEnter]);
    b.shown(1'000'000);
    CHECK(b.visible(1'000'000 + ChatBox::kShownUs) == 1.0f && b.visible(1'000'000 + ChatBox::kShownUs + ChatBox::kFadeUs) == 0.0f);
    const float half = b.visible(1'000'000 + ChatBox::kShownUs + ChatBox::kFadeUs / 2);
    CHECK(half > 0.4f && half < 0.6f);
    b.open();
    for (int i = 0; i < 300; ++i) b.type('m');
    CHECK(b.text().size() == kMaxChatText);
    b.close();
    CHECK(b.take().empty());
}

}  // namespace

int main() {
    test_text();
    test_lines();
    test_flood_and_without();
    test_asks();
    test_box();
    return finish("chat");
}
