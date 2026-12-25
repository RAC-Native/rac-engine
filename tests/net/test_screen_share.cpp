// rac/net/screen_share.h: a member's screen reaches those who ask and nobody else, over a bad network too; it stops when its owner
// says so, with nothing more read or sent; a member without the capability plays on; through a relay it is the small picture and
// all screens together stay under the limit; a member that sends more than it was asked for, or what is not its own, is cut.
#include <rac/net/screen_share.h>

#include <chrono>
#include <cmath>
#include <set>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;
constexpr int kW = 640, kH = 360;

struct World {
    struct Machine {
        std::unique_ptr<Session> session;
        std::shared_ptr<ScreenFeed> feed = std::make_shared<ScreenFeed>();
        std::unique_ptr<ScreenShare> share;
        int given = 0;
        uint64_t got = 0;  // bytes of screens that came
        std::vector<uint8_t> said;  // its last packet, as it left
    };
    LoopbackNetwork net{17};
    uint64_t now = 1'000'000;
    std::vector<std::unique_ptr<Machine>> m;
    std::vector<uint8_t> px = std::vector<uint8_t>(kW * kH * 4);
    int t = 0;
    bool still = false;

    void add(const std::string& name, bool share = true) {
        SessionConfig c;
        c.endpoint.hello.game_id = 4;
        c.endpoint.hello.build = "screen-test";
        if (share) c.endpoint.hello.capabilities = {{kCapabilityScreen, 1, false}};
        c.endpoint.seed = 1 + m.size();
        c.local_names = {name};
        c.max_players = 12;
        auto x = std::make_unique<Machine>();
        if (m.empty()) x->session = Session::host(net.create(), c);
        else x->session = Session::join(net.create(), c, m[0]->session->endpoint().transport().local_address(), now);
        if (share) x->share = std::make_unique<ScreenShare>(*x->session, x->feed);
        m.push_back(std::move(x));
    }
    ScreenShare& at(size_t i) { return *m[i]->share; }
    // the coders have their own thread: time stands still until what was given is coded
    void run(int frames) {
        for (int i = 0; i < frames; ++i) {
            now += kStep;
            net.set_time(now);
            bool gave = false;
            for (auto& x : m) {
                if (!x->share || !x->feed->due(now)) continue;
                if (!gave) draw();
                gave = true;
                ++x->given;
                x->feed->give(px.data(), kW, kH, kW * 4, now);
            }
            for (auto& x : m)
                while (gave && x->share && x->share->coding()) std::this_thread::sleep_for(std::chrono::microseconds(200));
            for (auto& x : m) {
                x->session->update(now);
                SessionEvent e;
                while (x->session->poll(e)) {
                    const bool own = e.kind == SessionEvent::Kind::kMessage && e.type >= kFirstScreenMessageType && e.type <= kLastScreenMessageType;
                    if (own && e.type == 38) x->got += e.data.size();
                    if (x->share) CHECK(x->share->on_event(e) == own);
                    else CHECK(!own);
                }
                if (x->share) x->share->update(now);
            }
        }
    }
    void draw() {
        if (!still) ++t;
        for (int y = 0; y < kH; ++y)
            for (int x = 0; x < kW; ++x) {
                uint8_t* q = &px[static_cast<size_t>(y * kW + x) * 4];
                const int v = (((x + t * 2) / 20 + y / 20) & 1) * 90 + ((x * 7 + t * 14) ^ (y * 5)) % 40;
                q[0] = static_cast<uint8_t>(60 + v), q[1] = static_cast<uint8_t>(80 + y / 4), q[2] = static_cast<uint8_t>(120 - v / 2), q[3] = 255;
            }
    }
    // a watched picture is a little behind: the screen stands still for a while before it is compared
    void settle() {
        still = true;
        run(60);
        still = false;
    }
    double error(size_t watcher, uint8_t of) {
        const auto p = m[watcher]->feed->picture(of);
        if (!p) return 1e9;
        std::vector<uint8_t> want(p->rgba.size());
        rac::screen::scale_rgba(px.data(), kW, kH, want.data(), p->w, p->h);
        double sum = 0;
        for (size_t i = 0; i < want.size(); ++i) sum += std::abs(want[i] - p->rgba[i]);
        return sum / static_cast<double>(want.size());
    }
};

void test_share() {
    World w;
    LinkConditions bad;
    bad.latency_us = 30'000, bad.jitter_us = 10'000, bad.loss = 0.02;
    w.net.set_conditions(bad);
    for (const char* n : {"host", "a", "b"}) w.add(n);
    w.add("old", false);
    w.run(120);
    for (size_t i = 0; i < 3; ++i) CHECK(w.at(i).available());
    // nobody shares by themselves, and one who shares is not read until somebody watches
    CHECK(w.at(0).shared().empty());
    const uint8_t a = w.m[1]->session->member(), b = w.m[2]->session->member();
    w.at(2).watch(a, true);  // (asked before it shares: nothing comes of it)
    w.run(30);
    w.at(2).watch(a, false);
    w.at(1).offer(true);
    w.run(60);
    for (size_t i = 0; i < 3; ++i) CHECK(w.at(i).shared_by(a) != nullptr && w.at(i).shared().size() == 1);
    CHECK(w.m[1]->given == 0);
    // guest to guest, and to the host
    w.at(2).watch(a, true);
    w.at(0).watch(a, true);
    w.run(240);
    CHECK(w.at(1).shared_by(a)->watchers.size() == 2);
    w.settle();
    CHECK(w.error(0, a) < 9 && w.error(2, a) < 9);
    CHECK(w.m[2]->feed->picture(a) && w.m[2]->feed->picture(a)->w == 480 && std::abs(w.m[2]->feed->picture(a)->aspect - 1.778f) < 0.01f);
    CHECK(!w.at(2).small_pictures(a));
    CHECK(w.m[3]->got == 0 && w.m[1]->feed->picture(a) == nullptr);
    // the rate: never above what was asked
    const uint64_t before = w.at(1).stats().bytes_sent;
    w.run(300);
    CHECK((w.at(1).stats().bytes_sent - before) * 8 / 5 < 640'000 && w.at(1).kbps() > 90);
    // both ways at once
    w.at(0).offer(true);
    w.run(30);
    w.at(1).watch(kHostMember, true);
    w.run(200);
    w.settle();
    CHECK(w.error(1, kHostMember) < 9);
    // it stops at once
    w.at(1).offer(false);
    const int given = w.m[1]->given;
    w.run(60);
    CHECK(w.m[1]->given == given);
    CHECK(w.at(2).shared_by(a) == nullptr && !w.at(2).watching(a) && w.m[2]->feed->picture(a) == nullptr && w.m[0]->feed->picture(a) == nullptr);
    // and again
    w.at(1).offer(true);
    w.run(30);
    w.at(2).watch(a, true);
    w.run(150);
    w.settle();
    CHECK(w.error(2, a) < 9);
    // the watcher leaves: the screen is no longer read. The one that shares leaves
    w.at(2).watch(a, false);
    w.run(30);
    const int still = w.m[1]->given;
    w.run(60);
    CHECK(w.m[1]->given == still);
    w.at(2).watch(a, true);
    w.run(60);
    w.m[1]->session->leave(w.now);
    w.run(90);
    CHECK(w.at(2).shared_by(a) == nullptr && w.m[2]->feed->picture(a) == nullptr);
    (void)b;
}

void test_relay() {
    World w;
    for (int i = 0; i < 6; ++i) w.add("p" + std::to_string(i));
    std::set<uint8_t> far;
    w.at(0).relayed = [&](uint8_t m) { return far.count(m) != 0; };
    w.run(60);
    std::vector<uint8_t> id;
    for (auto& x : w.m) id.push_back(x->session->member());
    far = {id[3], id[4], id[5]};
    for (size_t i = 0; i < 6; ++i) w.at(i).offer(true);
    w.run(80);
    // a near one watched by a near and a far one: both sizes; a far one: the small one for all
    w.at(2).watch(id[1], true);
    w.at(3).watch(id[1], true);
    w.at(1).watch(id[4], true);
    w.run(240);
    CHECK(!w.at(2).small_pictures(id[1]) && w.at(3).small_pictures(id[1]) && w.at(1).small_pictures(id[4]));
    w.settle();
    CHECK(w.error(2, id[1]) < 9 && w.error(3, id[1]) < 9 && w.error(1, id[4]) < 9);
    // everyone far watches three: the relay's part stays under its limit
    for (size_t i = 3; i < 6; ++i)
        for (size_t k = 0; k < 6; ++k) w.at(i).watch(id[k], true);
    w.run(120);
    uint64_t was = 0, is = 0;
    const auto count = [&] {
        uint64_t n = 0;
        for (size_t i = 3; i < 6; ++i) n += w.m[i]->got + w.at(i).stats().bytes_sent;
        return n;
    };
    was = count();
    w.run(300);
    is = count();
    CHECK(is > was && (is - was) * 8 / 5 < static_cast<uint64_t>(kRelayKbps) * 1100);
    // the way becomes a direct one: the large picture
    far.clear();
    w.run(300);
    w.settle();
    CHECK(!w.at(3).small_pictures(id[1]) && w.error(3, id[1]) < 9);
}

void test_hostile() {
    World w;
    for (const char* n : {"host", "a", "b"}) w.add(n);
    w.run(60);
    const uint8_t a = w.m[1]->session->member();
    w.at(1).offer(true);
    w.run(20);
    w.at(2).watch(a, true);
    w.run(120);
    w.settle();
    CHECK(w.error(2, a) < 9);
    // a flood
    std::vector<uint8_t> body(982, 7);
    body[0] = a, body[1] = kScreenMain;
    const uint64_t was = w.m[2]->got;
    for (int i = 0; i < 120; ++i) {
        for (int k = 0; k < 40; ++k) w.m[1]->session->send(kHostMember, Channel::kUnreliable, 38, body.data(), body.size());
        w.run(1);
    }
    CHECK(w.m[0]->share->stats().dropped > 3000);
    CHECK((w.m[2]->got - was) * 8 / 2 < 1'600'000);
    // another's name, a screen not shared, every type with anything in it; a guest straight to another
    const uint64_t refused = w.m[0]->share->stats().refused;
    body[0] = a;
    w.m[2]->session->send(kHostMember, Channel::kUnreliable, 38, body.data(), body.size());
    body[0] = w.m[2]->session->member();
    w.m[2]->session->send(kHostMember, Channel::kUnreliable, 38, body.data(), body.size());
    w.run(10);
    CHECK(w.m[0]->share->stats().refused == refused + 2);
    w.m[1]->session->send(w.m[2]->session->member(), Channel::kUnreliable, 38, body.data(), body.size());
    w.run(10);
    CHECK(w.at(2).stats().refused == 1);
    uint32_t x = 12345;
    for (int i = 0; i < 4000; ++i) {
        std::vector<uint8_t> r((x = x * 1664525u + 1013904223u) >> 24);
        for (uint8_t& v : r) v = static_cast<uint8_t>((x = x * 1664525u + 1013904223u) >> 24);
        if (!r.empty() && i % 2) r[0] = static_cast<uint8_t>(r[0] % 4);
        const uint32_t type = 36 + (x >> 28) % 4;
        const size_t from = i % 3;
        if (from == 0) w.m[0]->session->send(kAllMembers, Channel::kReliable, type, r.data(), r.size());
        else w.m[from]->session->send(kHostMember, Channel::kReliable, type, r.data(), r.size());
        if (i % 20 == 0) w.run(1);
    }
    w.run(30);
    for (auto& m : w.m) CHECK(!m->session->ended());
}

// many small pictures in a row: they are rebuilt a limited number of times a second, large ones not at all, and the screen comes back
void test_often() {
    World w;
    for (const char* n : {"host", "a", "b"}) w.add(n);
    w.run(60);
    const uint8_t a = w.m[1]->session->member();
    w.at(1).offer(true);
    w.run(20);
    w.at(2).watch(a, true);
    w.run(120);
    w.settle();
    CHECK(w.error(2, a) < 9);
    uint16_t number = 20'000;
    const auto flood = [&](int bw, int bh) {
        uint64_t shown = 0, last = w.m[2]->feed->picture(a) ? w.m[2]->feed->picture(a)->number : 0;
        for (int i = 0; i < 240; ++i) {
            for (int k = 0; k < 4; ++k) {
                ++number;
                const uint8_t body[16] = {a, kScreenMain, static_cast<uint8_t>(number), static_cast<uint8_t>(number >> 8), static_cast<uint8_t>(bw),
                                          static_cast<uint8_t>(bh), 0xf0, 0x06, 20, 0, 0, 0, 1, 0, 0, 0};
                w.m[1]->session->send(kHostMember, Channel::kUnreliable, 38, body, sizeof body);
            }
            w.run(1);
            const auto p = w.m[2]->feed->picture(a);
            if (p) CHECK(p->w * p->h <= 200'000);
            if (p && p->number > last) shown += p->number - last, last = p->number;
        }
        return shown;
    };
    const uint64_t shown = flood(30, 17);  // four seconds
    CHECK(shown > 0 && shown <= 4 * 30 + 9);
    const uint64_t refused = w.at(2).stats().refused;
    flood(60, 34);
    CHECK(w.at(2).stats().refused > refused + 100);
    w.run(60 * 6);
    w.settle();
    CHECK(w.error(2, a) < 9);
}

// a host that knows nothing of it
void test_old_host() {
    World w;
    w.add("old host", false);
    w.add("a");
    w.add("b");
    w.run(60);
    w.at(1).offer(true);
    w.run(60);
    CHECK(!w.at(1).available() && !w.at(2).available() && w.at(2).shared().empty() && w.m[1]->given == 0);
    CHECK(!w.m[0]->session->ended() && !w.m[1]->session->ended());
}

}  // namespace

int main(int argc, char** argv) {
    const std::string only = argc > 1 ? argv[1] : "";
    if (only.empty() || only == "share") test_share();
    if (only.empty() || only == "relay") test_relay();
    if (only.empty() || only == "hostile") test_hostile();
    if (only.empty() || only == "often") test_often();
    if (only.empty() || only == "old") test_old_host();
    return finish("net_screen_share");
}
