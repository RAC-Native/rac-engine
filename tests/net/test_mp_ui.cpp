#include <rac/ui/mp.h>
#include "check.h"

using namespace rac::ui::mp;
namespace net = rac::net;

namespace {
void browser() {
    net::DirectoryView dir;
    Browser b;
    b.refresh(dir, {}, {}, 2);
    CHECK(b.state() == State::kSearching && !b.current());
    dir.state = net::Directory::State::kReady;
    b.refresh(dir, {}, {}, 2);
    CHECK(b.state() == State::kEmpty);
    net::DirectoryGame g;
    g.compatible = true;
    g.id = "one";
    g.name = "same name";
    g.mode = "heroes";
    g.map = "Veldin";
    g.players = g.max_players = 4;
    dir.games.push_back(g);
    g.id = "two";
    g.players = 1;
    g.compatible = false;
    dir.games.push_back(g);
    g.id = "three";
    g.compatible = g.playing = true;
    dir.games.push_back(g);
    g.id = "four";
    g.drop_in = true;
    g.extra.emplace_back("tag", "123");
    dir.games.push_back(g);
    Local local;
    local.server.address = net::Address::loopback(42);
    local.server.rtt_us = 9500;
    local.server.compatible = true;
    local.server.max_players = 4;
    local.tag = "123";
    b.refresh(dir, {local}, {}, 2);
    CHECK(b.rows().size() == 4 && b.current()->target == "four" && b.current()->ping_ms == 9);
    CHECK(b.rows()[1].block == Block::kFull && b.rows()[2].block == Block::kBuild && b.rows()[3].block == Block::kClosed);
    b.move(9);
    CHECK(b.top() == 2 && b.current()->target == "three");
    dir.games.erase(dir.games.begin());
    b.refresh(dir, {}, {}, 1);
    CHECK(b.top() == 2 && b.current()->target == "three");
    b.cycle(1);
    CHECK(!b.current());
    b.refresh(dir, {local, local}, {}, 3);
    CHECK(b.rows().size() == 1 && b.current()->route == Route::kAddress && b.current()->players == 1);
    b.cycle(1);
    Filter f;
    f.sort = Column::kName;
    b.refresh(dir, {}, {{"b","code",true},{"a","addr",false}}, 2, f);
    CHECK(b.rows().size() == 2 && b.current()->name == "a");
    b.cycle(1);
    b.refresh(dir, {}, {}, 2);
    CHECK(b.current()->target == "three");
    f.mode = "heroes";
    f.joinable_only = true;
    b.refresh(dir, {}, {}, 2, f);
    CHECK(b.rows().size() == 1 && b.top() == 0);
    dir.problem = "timeout";
    b.refresh(dir, {}, {}, 2);
    CHECK(!b.current() && b.state() == State::kError && b.problem == "timeout");
    dir.off = true;
    b.refresh(dir, {}, {}, 2);
    CHECK(b.state() == State::kOffline);
}

void room() {
    Room r;
    net::LobbyRow host, guest;
    host.member = 0;
    host.local = host.host = true;
    guest.member = 3;
    r.refresh({host, guest}, 4, true);
    CHECK(!r.can_start && r.free == 2 && r.archive_server.empty());
    CHECK(r.confirm_kick(3) && !r.confirm_kick(0));
    guest.ready = true;
    r.refresh({host, guest, guest}, 4, true, "example.test");
    CHECK(r.can_start && r.players.back().couch && r.archive_server == "example.test");
    r.refresh({host}, 4, true);
    CHECK(!r.confirm_kick(3));
    r.refresh({host, guest}, 4, false);
    CHECK(!r.can_start && !r.confirm_kick(3));
}

void field() {
    using F = Keyboard::Field;
    Keyboard code(F::kCode, "", 8);
    CHECK(code.insert("k7qm2xa") && code.text() == "K7QM-2XA" && code.complete());
    CHECK(!code.insert("A"));
    code.seek(-1);
    code.seek(-1);
    code.erase();
    CHECK(code.text() == "K7QM-XA" && code.caret() == 4);
    CHECK(code.insert("2") && code.complete());
    Keyboard address(F::kAddress, "", 64);
    address.layer(1);
    CHECK(address.insert("[::1]:90") && !address.insert(" ") && address.complete());
    Keyboard name(F::kName, "Aè", 4);
    name.seek(-1);
    CHECK(name.insert("B") && name.text() == "ABè" && !name.insert("C"));
    name.erase();
    CHECK(name.text() == "Aè");
    name.seek(1);
    name.erase();
    CHECK(name.text() == "A");
    name.layer(2);
    CHECK(name.press() && name.text() == "Aà");
    name.move(-1, -1);
    CHECK(name.row() == 4 && name.column() == 9);
    Keyboard chat(F::kChat, "", 300);
    CHECK(chat.insert(" /help ") && !chat.insert("\n") && !chat.insert("\xff"));
    CHECK(!chat.insert(std::string(net::kMaxChatText, 'z')));
}

void pane() {
    ChatPane p;
    auto measure = [](std::string_view s) { return float(s.size()); };
    CHECK(!p.unread() && p.opacity(0) == 0);
    p.append({{1, 0, "A", "ciao è", 100}});
    CHECK(p.unread() && p.slide(100) == 1 && p.slide(150000) == 0);
    CHECK(p.opacity(7'750'100) == .5f && p.opacity(8'000'100) == 0);
    p.open(true);
    CHECK(!p.unread() && p.opacity(8'000'100) == 1);
    auto l = p.lines(7, 2, 4, measure);
    CHECK(l.size() == 2 && l[0].text == "A: ciao" && l[1].text == "è" && l[1].continuation);
    p.append({{0, net::kNoMember, "", "ok", 200}, Channel::kSystem});
    p.scroll(1);
    l = p.lines(7, 2, 2, measure);
    CHECK(l[0].text == "A: ciao");
    p.append({{0, net::kNoMember, "", "new", 210}, Channel::kServer});
    CHECK(p.lines(7, 2, 2, measure)[0].text == "A: ciao" && p.unread());
    p.scroll(-10);
    l = p.lines(7, 2, 2, measure);
    CHECK(!p.unread() && l[0].channel == Channel::kSystem && l[1].channel == Channel::kServer);
    for (unsigned i = 0; i < 30; ++i) p.append({{i, 1, "", "ù", i}});
    CHECK(p.lines(0, 5, 50, measure).size() == net::kChatKept);
    Toasts toasts;
    toasts.push("a", 0, 5);
    toasts.push("a", 1, 10);
    toasts.push("b", 2, 2);
    CHECK(toasts.visible(4).size() == 1 && toasts.visible(11).empty());
}
}  // namespace

int main() {
    browser();
    room();
    field();
    pane();
    return finish("net_mp_ui");
}
