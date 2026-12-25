// rac/net/code.h and rac/net/lobby.h on the simulated network: codes format and parse (versions, relays, typos); a host
// on the LAN and a relay at once, a guest joining with its code and another from the LAN list, the rows, the lobby's
// options (host may pause) and the game's settings, start; a kick and the host leaving, each with its reason; a code on
// another relay than the default; a bad code, a newer code, an unknown code.
#include <rac/net/lobby.h>

#include <map>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;

void test_codes() {
    const std::string c = format_code(0x12345678u);
    CHECK(c.size() == 8 && c[4] == '-');
    SessionCode p;
    CHECK(parse_code(c, p) && p.session == 0x12345678u && p.version == kCodeVersion && p.relay.empty());
    std::string lower = c;
    for (char& ch : lower) ch = static_cast<char>(ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch);
    CHECK(parse_code(lower, p) && p.session == 0x12345678u);              // (case-free)
    CHECK(parse_code(" " + c.substr(0, 4) + " " + c.substr(5) + " ", p));  // (spaces)
    CHECK(parse_code("0000-00I", p) && p.session == 1);                    // (I reads as 1)
    CHECK(parse_code("0000-00O", p) && p.session == 0);                    // (O as 0)
    CHECK(!parse_code("0000-00U", p));                                     // (not in the alphabet)
    CHECK(!parse_code("0000-00", p) && !parse_code("0000-0000", p));       // (length)
    HostKey key{};
    for (size_t i = 0; i < key.size(); ++i) key[i] = static_cast<uint8_t>(i * 37 + 200);
    const std::string t = format_host_key(key), k = format_code(0x12345678u, "relay.example.org", &key);
    CHECK(t.size() == kHostKeyTextSize && k == c + "@relay.example.org#" + t);
    CHECK(parse_code(" " + k + " ", p) && p.session == 0x12345678u && p.relay == "relay.example.org" && p.key == key);
    CHECK(parse_code(c + "#" + t, p) && p.relay.empty() && p.key == key);
    CHECK(parse_code(c, p) && !p.key);
    CHECK(!parse_code(c + "#", p) && !parse_code(c + "#" + t.substr(1), p) && !parse_code(c + "#" + t + "A", p));
    HostKey other;
    std::string bad = t;
    bad[5] = '+';
    CHECK(!parse_host_key(bad, other));
    bad = t;
    ++bad[42];  // (bits past the key's: a second text for the same key)
    CHECK(!parse_host_key(bad, other));
    const std::string r = format_code(0xffffffffu, "relay.example.org:47111");
    CHECK(parse_code(r, p) && p.session == 0xffffffffu && p.relay == "relay.example.org:47111");
    CHECK(!parse_code(c + "@", p) && !parse_code(c + "@a b", p));          // (an empty or malformed relay)
    CHECK(parse_code("G000-000", p) && p.version == 4);                    // (a later format: told apart)
}

struct Net {
    LoopbackNetwork net{31};
    uint64_t now = 1'000'000;
    std::map<std::string, Address> names;
    std::vector<std::unique_ptr<RelayServer>> relays;
    std::vector<LobbyModel*> lobbies;

    LobbyConfig config(uint64_t seed) {
        LobbyConfig c;
        c.hello.game_id = 4;
        c.hello.build = "lobby-test";
        c.hello.capabilities = {{"sim:toy-1", 1, true}};
        c.default_relay = "relay.test";
        c.open = [this](uint16_t) { return net.create(); };
        c.resolve = [this](const std::string& t, uint16_t, std::string* err) {
            auto it = names.find(t);
            if (it == names.end()) {
                if (err) *err = "cannot resolve " + t;
                return Address{};
            }
            return it->second;
        };
        c.lan_broadcast = LoopbackNetwork::broadcast();
        c.seed = seed;
        return c;
    }
    void add_relay(const std::string& name, uint64_t seed) {
        RelayConfig rc;
        rc.seed = seed;
        relays.push_back(std::make_unique<RelayServer>(net.create(), rc));
        names[name] = relays.back()->transport().local_address();
    }
    void frames(int n) {
        for (int i = 0; i < n; ++i) {
            now += kStep;
            net.set_time(now);
            for (auto& r : relays) r->update(now);
            for (LobbyModel* l : lobbies) {
                l->update(now);
                // (once running the game drives the session, through Lockstep or Rollback: here, the session itself)
                if (l->state() == LobbyState::kRunning) {
                    l->session()->update(now);
                    SessionEvent e;
                    while (l->session()->poll(e)) {}
                }
            }
        }
    }
};

// a lobby with a Start of its own (start_now): not while a guest is not ready, and then nothing changes; the host needs no
// readiness of its own; alone, at once
void test_start_now() {
    Net w;
    w.add_relay("relay.test", 5);
    LobbyModel a(w.config(1)), b(w.config(2)), c(w.config(3));
    w.lobbies = {&a, &b, &c};
    HostOptions o;
    o.local_names = {"Ratchet"};
    CHECK(a.host(o, w.now));
    w.frames(20);
    CHECK(b.join_code(a.code(), {"Clank"}, w.now));
    w.frames(60);
    CHECK(!b.start_now(1));  // (a guest)
    CHECK(a.not_ready().size() == 1 && a.not_ready()[0].name == "Clank" && b.not_ready().size() == 1 && b.not_ready()[0].local);
    CHECK(!a.start_now(1) && a.state() == LobbyState::kHosting && !a.rows()[0].ready);
    CHECK(b.set_ready(true));
    w.frames(30);
    CHECK(a.not_ready().empty() && b.not_ready().empty());
    CHECK(b.set_ready(false));
    w.frames(30);
    CHECK(!a.start_now(1));
    CHECK(b.set_ready(true));
    w.frames(30);
    CHECK(a.start_now(1) && a.state() == LobbyState::kRunning);
    w.frames(30);
    CHECK(b.state() == LobbyState::kRunning);
    CHECK(c.host(o, w.now));
    w.frames(20);
    CHECK(c.start_now(1) && c.state() == LobbyState::kRunning);
}

void test_flow() {
    Net w;
    w.add_relay("relay.test", 5);
    LobbyModel a(w.config(1)), b(w.config(2)), c(w.config(3));
    w.lobbies = {&a, &b, &c};

    HostOptions o;
    o.local_names = {"Ratchet"};
    o.name = "Arena night";
    o.game_settings = {7, 8};
    CHECK(a.host(o, w.now));
    CHECK(a.state() == LobbyState::kOpening && a.is_host());
    w.frames(20);
    CHECK(a.state() == LobbyState::kHosting);
    const std::string code = a.code();
    CHECK(code.size() == 8 && code.find('@') == std::string::npos);  // (the default relay: no suffix)
    CHECK(a.rows().size() == 1 && a.rows()[0].local && a.rows()[0].host);

    // b with the code, through the relay
    CHECK(b.join_code(code, {"Clank"}, w.now));
    CHECK(b.state() == LobbyState::kFinding);
    w.frames(60);
    CHECK(b.state() == LobbyState::kLobby);
    // c from the LAN list, directly at the host's socket
    c.browse_lan(true);
    w.frames(90);
    const LanServer* found = nullptr;
    for (const auto& s : c.lan())
        if (s.info == std::vector<uint8_t>(o.name.begin(), o.name.end())) found = &s;
    CHECK(found != nullptr);
    if (found) CHECK(c.join_lan(*found, {"Qwark"}, w.now));
    w.frames(60);
    CHECK(c.state() == LobbyState::kLobby);
    CHECK(a.rows().size() == 3 && b.rows().size() == 3 && c.rows().size() == 3);
    // the rows: on the host, b's ping known; c reached it directly, b too once punched (both on one simulated network)
    bool b_row = false;
    for (const auto& r : a.rows())
        if (r.name == "Clank") b_row = r.ping_ms > 0 && !r.local && !r.host;
    CHECK(b_row);

    // the lobby's options and the game's settings, seen by the guests
    CHECK(b.host_can_pause() && b.game_settings() == std::vector<uint8_t>({7, 8}));
    CHECK(a.set_host_can_pause(false) && a.set_game_settings({9}));
    CHECK(!b.set_host_can_pause(true));  // (a guest cannot)
    w.frames(20);
    CHECK(!b.host_can_pause() && b.game_settings() == std::vector<uint8_t>({9}));

    // a second player on b's machine (press Start on another pad): four of four; b's readiness goes back to not ready
    CHECK(b.can_change_local_players());
    b.set_ready(true);
    w.frames(20);
    CHECK(b.set_local_players({"Clank", "Big Al"}));
    w.frames(20);
    CHECK(a.rows().size() == 4 && c.rows().size() == 4 && b.local_players() == std::vector<std::string>({"Clank", "Big Al"}));
    bool b_ready = true;
    for (const auto& r : a.rows())
        if (r.member == b.session()->member()) b_ready = b_ready && r.ready;
    CHECK(!b_ready);
    CHECK(!c.set_local_players({"Qwark", "Skidd"}));  // (five would not fit in four)
    CHECK(!c.set_local_players({}));                  // (a guest keeps one at least)
    // the host's couch too, then back to one each (b's first player keeps its slot)
    const uint8_t clank_slot = [&] {
        for (const auto& r : a.rows())
            if (r.name == "Clank") return r.slot;
        return uint8_t(0xff);
    }();
    CHECK(b.set_local_players({"Clank"}));
    w.frames(20);  // (the host counts b's two players until b's change arrives)
    CHECK(a.set_local_players({"Ratchet", "Helga"}));
    w.frames(20);
    CHECK(b.rows().size() == 4 && a.local_players() == std::vector<std::string>({"Ratchet", "Helga"}));
    CHECK(a.set_local_players({"Ratchet"}));
    w.frames(20);
    bool clank_kept = false;
    for (const auto& r : c.rows())
        if (r.name == "Clank") clank_kept = r.slot == clank_slot;
    CHECK(c.rows().size() == 3 && clank_kept);

    // ready, start
    CHECK(!a.start(1));
    for (LobbyModel* l : w.lobbies) l->set_ready(true);
    w.frames(20);
    CHECK(a.start(42));
    w.frames(20);
    CHECK(a.state() == LobbyState::kRunning && b.state() == LobbyState::kRunning && c.state() == LobbyState::kRunning);
    SessionEvent e;
    bool started = false;
    while (b.poll(e)) started = started || (e.kind == SessionEvent::Kind::kStarted && e.seed == 42);
    CHECK(started);
    CHECK(b.session() && b.session()->roster().phase == Roster::Phase::kRunning);
}

void test_kick_and_close() {
    Net w;
    w.add_relay("relay.test", 6);
    LobbyModel a(w.config(1)), b(w.config(2)), c(w.config(3));
    w.lobbies = {&a, &b, &c};
    HostOptions o;
    o.local_names = {"Ratchet"};
    a.host(o, w.now);
    w.frames(20);
    b.join_code(a.code(), {"Clank"}, w.now);
    c.join_code(a.code(), {"Qwark"}, w.now);
    w.frames(80);
    CHECK(b.state() == LobbyState::kLobby && c.state() == LobbyState::kLobby);
    uint8_t cm = kNoMember;
    for (const auto& r : a.rows())
        if (r.name == "Qwark") cm = r.member;
    CHECK(a.kick(cm));
    w.frames(30);
    CHECK(c.state() == LobbyState::kEnded && c.end().why == LobbyEnd::Why::kSession && c.end().reason == Reason::kKicked);
    CHECK(a.rows().size() == 2);
    a.leave(w.now);
    CHECK(a.state() == LobbyState::kEnded && a.end().why == LobbyEnd::Why::kLeft);
    w.frames(30);
    CHECK(b.state() == LobbyState::kEnded && b.end().reason == Reason::kSessionClosed);
    // back to the menu, and again
    b.reset();
    CHECK(b.state() == LobbyState::kIdle);
}

void test_other_relay_and_errors() {
    Net w;
    w.add_relay("relay.test", 7);
    w.add_relay("community.example:47111", 8);
    LobbyConfig ac = w.config(1);
    ac.relay = "community.example:47111";  // (the host's own choice of relay)
    LobbyModel a(ac), b(w.config(2)), d(w.config(4));
    w.lobbies = {&a, &b, &d};
    HostOptions o;
    o.local_names = {"Ratchet"};
    o.lan = false;
    a.host(o, w.now);
    w.frames(20);
    const std::string code = a.code();
    CHECK(code.find("@community.example:47111") == 8);
    CHECK(b.join_code(code, {"Clank"}, w.now));  // (b's default relay is relay.test: the code names the other)
    w.frames(60);
    CHECK(b.state() == LobbyState::kLobby);

    // the full code holds the guest to this host: with another's key it does not connect, though the relay led it there
    const std::string full = a.full_code();
    CHECK(a.host_key() && full == code + "#" + format_host_key(*a.host_key()) && !b.host_key());
    HostKey wrong = *a.host_key();
    wrong[0] ^= 1;
    d.join_code(code + "#" + format_host_key(wrong), {"Nefarious"}, w.now);
    w.frames(500);
    CHECK(d.state() == LobbyState::kEnded && d.end().detail.find("is not the host") != std::string::npos);
    d.reset();
    d.join_code(full, {"Nefarious"}, w.now);
    w.frames(60);
    CHECK(d.state() == LobbyState::kLobby);
    d.leave(w.now);
    w.frames(30);
    d.reset();

    d.join_code("nonsense", {"Nefarious"}, w.now);
    CHECK(d.state() == LobbyState::kEnded && d.end().why == LobbyEnd::Why::kBadCode);
    d.reset();
    d.join_code("G000-000", {"Nefarious"}, w.now);
    CHECK(d.end().why == LobbyEnd::Why::kNewerCode);
    d.reset();
    d.join_code(format_code(0x0badf00du), {"Nefarious"}, w.now);  // (no such session on relay.test)
    w.frames(30);
    CHECK(d.state() == LobbyState::kEnded && d.end().why == LobbyEnd::Why::kNoSuchCode);
    d.reset();
    d.join_code(format_code(1, "nowhere.example"), {"Nefarious"}, w.now);
    CHECK(d.end().why == LobbyEnd::Why::kRelayUnreachable);
}

}  // namespace

// a host of the first session version (no local player changes): the guest is told it cannot, and the lobby works
void test_old_host() {
    Net w;
    LobbyModel a([&] {
        LobbyConfig c = w.config(7);
        c.hello.capabilities.push_back({kCapabilitySession, 1, true});
        return c;
    }()),
        b(w.config(8));
    w.lobbies = {&a, &b};
    HostOptions o;
    o.local_names = {"Ratchet"};
    o.relay = false;
    CHECK(a.host(o, w.now));
    b.browse_lan(true);
    w.frames(90);
    CHECK(!b.lan().empty());
    if (!b.lan().empty()) CHECK(b.join_lan(b.lan()[0], {"Clank"}, w.now));
    w.frames(60);
    CHECK(b.state() == LobbyState::kLobby && !b.can_change_local_players() && !b.set_local_players({"Clank", "Al"}));
    CHECK(a.can_change_local_players());  // (the host's own couch is its own business)
}

// LobbyConfig::punching: a guest joined by code reaches the host directly once punched (on, the default), or stays relayed
// (off, on either side: rac1's RAC1_NET_PUNCH=0, a relay-only run)
void test_punching_choice() {
    for (int mode = 0; mode < 4; ++mode) {  // (0 both on, 1 the host off, 2 the guest off, 3 both on, no port asked for)
        Net w;
        w.add_relay("relay.test", 5);
        LobbyConfig ca = w.config(11), cb = w.config(12);
        ca.punching = mode != 1;
        cb.punching = mode != 2;
        CHECK(!ca.port_mapping && !cb.port_mapping);  // (off until the player chooses it)
        ca.port_mapping = mode != 3;
        int asked = 0;  // (the host's router: LobbyConfig::port_mapping, with punching)
        ca.open_port = [&asked](uint16_t) {
            ++asked;
            return std::unique_ptr<PortMapper>();
        };
        LobbyModel a(ca), b(cb);
        w.lobbies = {&a, &b};
        HostOptions o;
        o.local_names = {"Ratchet"};
        o.lan = false;
        CHECK(a.host(o, w.now));
        w.frames(20);
        CHECK(b.join_code(a.code(), {"Clank"}, w.now));
        w.frames(240);
        CHECK(b.state() == LobbyState::kLobby);
        bool seen = false, direct = false;
        for (const auto& r : a.rows())
            if (r.name == "Clank") {
                seen = true;
                direct = r.direct;
            }
        CHECK(seen);
        CHECK(direct == (mode == 0 || mode == 3));
        CHECK(asked == (mode == 0 || mode == 2 ? 1 : 0));
        std::string line;
        if (direct) CHECK(a.poll_log(line) && line.find(": direct (hole punching") != std::string::npos && !a.poll_log(line));
        // changed while playing: on asks (once), off again closes it; with punching off nothing is asked
        a.set_port_mapping(false);
        a.set_port_mapping(true);
        w.frames(5);
        CHECK(asked == (mode == 1 ? 0 : mode == 3 ? 1 : 2));
        if (mode == 2) CHECK(a.poll_log(line) && line.rfind("Clank: relayed (", 0) == 0);
    }
}

// LobbyConfig::by_address: a host hears the internet's addresses only when it says so; its home network, its code and the
// relay's players (punched or not) always. Here "the internet" is one endpoint's number
void test_by_address() {
    for (const bool punching : {true, false}) {
        Net w;
        w.add_relay("relay.test", 5);
        Address outside, host_at;
        LobbyConfig ca = w.config(21), cb = w.config(22), cc = w.config(23), cd = w.config(24);
        ca.punching = punching;
        ca.at_home = [&](const Address& a) { return !(a == outside); };
        ca.open = [&](uint16_t) {
            auto t = w.net.create();
            host_at = t->local_address();
            return t;
        };
        cc.open = cd.open = [&](uint16_t) {
            auto t = w.net.create();
            outside = t->local_address();
            return t;
        };
        cc.at_home = [&](const Address& a) { return !(a == host_at); };
        LobbyModel a(ca), b(cb), c(cc), d(cd);
        w.lobbies = {&a, &b, &c, &d};
        HostOptions o;
        o.local_names = {"Ratchet"};
        CHECK(a.host(o, w.now));
        w.frames(20);
        const auto in = [&](const char* name) {
            for (const auto& r : a.rows())
                if (r.name == name) return true;
            return false;
        };
        // off (the default): not on its LAN list, no answer at all, and the player is told to ask for the code
        const uint64_t before = a.session()->endpoint().rejected_datagrams();
        CHECK(c.join_address(host_at, {"Outside"}, w.now));
        w.frames(400);
        CHECK(a.session()->endpoint().rejected_datagrams() > before);
        CHECK(c.state() == LobbyState::kEnded && c.end().reason == Reason::kTimeout && c.end().ask_for_code && !in("Outside"));
        c.browse_lan(true);
        w.frames(90);
        CHECK(c.lan().empty());
        c.browse_lan(false);
        // the same player with the code
        c.reset();
        CHECK(!c.end().ask_for_code && c.join_code(a.code(), {"Outside"}, w.now));
        w.frames(240);
        CHECK(c.state() == LobbyState::kLobby && in("Outside"));
        c.leave(w.now);
        w.frames(30);
        c.reset();
        // the home network, from its list
        b.browse_lan(true);
        w.frames(90);
        CHECK(!b.lan().empty() && b.join_lan(b.lan()[0], {"Home"}, w.now));
        w.frames(60);
        CHECK(b.state() == LobbyState::kLobby && in("Home"));
        // turned on while hosting: in by the address; off again: who is in stays, nobody else comes
        a.set_by_address(true);
        CHECK(c.join_address(host_at, {"Outside"}, w.now));
        w.frames(60);
        CHECK(c.state() == LobbyState::kLobby && in("Outside"));
        a.set_by_address(false);
        w.frames(600);
        CHECK(c.state() == LobbyState::kLobby && in("Outside"));
        c.leave(w.now);
        w.frames(30);
        CHECK(d.join_address(host_at, {"Late"}, w.now));
        w.frames(400);
        CHECK(d.state() == LobbyState::kEnded && !in("Late") && a.rows().size() == 2);
    }
}

int main() {
    test_codes();
    test_start_now();
    test_flow();
    test_kick_and_close();
    test_other_relay_and_errors();
    test_old_host();
    test_punching_choice();
    test_by_address();
    return finish("net_lobby");
}
