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

struct World {
    struct Machine {
        std::unique_ptr<Session> session;
        std::shared_ptr<ScreenFeed> feed = std::make_shared<ScreenFeed>();
        std::unique_ptr<ScreenShare> share;
        int given = 0;
        uint64_t got = 0;  // bytes of screens that came
        std::vector<uint8_t> said;  // its last packet, as it left
    };
    int kW = 640, kH = 360;
    int first = -1;                    // a member played by hand: what it is sent
    std::set<uint8_t> layers;
    std::vector<uint8_t> asked, said;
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
    // the coders and the readers have their own threads: time stands still until what they were given is done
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
            const auto settled = [&] {
                for (auto& x : m)
                    while (x->share && x->share->coding()) std::this_thread::sleep_for(std::chrono::microseconds(100));
            };
            settled();
            for (auto& x : m) {
                x->session->update(now);
                SessionEvent e;
                while (x->session->poll(e)) {
                    const bool own = e.kind == SessionEvent::Kind::kMessage && e.type >= kFirstScreenMessageType && e.type <= kLastScreenMessageType;
                    if (own && e.type == 38) x->got += e.data.size();
                    if (own && x.get() == (first >= 0 ? m[static_cast<size_t>(first)].get() : nullptr)) {
                        if (e.type == 38) layers.insert(e.data[1]);
                        if (e.type == 37 && e.data[0] == 2) asked = e.data;
                        if (e.type == 36) said = e.data;
                        continue;
                    }
                    if (x->share) CHECK(x->share->on_event(e) == own);
                    else CHECK(!own);
                }
                if (x->share) x->share->update(now);
            }
            settled();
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
    for (size_t i = 0; i < 3; ++i) w.at(i).watch_as(ScreenQuality::kLow);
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
    CHECK((w.at(1).stats().bytes_sent - before) * 8 / 5 < 950'000 && w.at(1).kbps() > 90);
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
    w.at(2).watch_as(ScreenQuality::kLow);
    w.at(2).watch(a, true);
    w.run(120);
    w.settle();
    CHECK(w.error(2, a) < 9);
    // a flood
    std::vector<uint8_t> body(982, 7);
    body[0] = a, body[1] = kScreenLow;
    const uint64_t was = w.m[2]->got;
    for (int i = 0; i < 120; ++i) {
        for (int k = 0; k < 40; ++k) w.m[1]->session->send(kHostMember, Channel::kUnreliable, 38, body.data(), body.size());
        w.run(1);
    }
    CHECK(w.m[0]->share->stats().dropped > 3000);
    CHECK((w.m[2]->got - was) * 8 / 2 < 2'300'000);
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

// many small pictures in a row: they are rebuilt a limited number of times a second, ones larger than their layer not at all, and the screen comes back
void test_often() {
    World w;
    for (const char* n : {"host", "a", "b"}) w.add(n);
    w.run(60);
    const uint8_t a = w.m[1]->session->member();
    w.at(1).offer(true);
    w.run(20);
    w.at(2).watch_as(ScreenQuality::kLow);
    w.at(2).watch(a, true);
    w.run(120);
    w.settle();
    CHECK(w.error(2, a) < 9);
    uint16_t number = 20'000;
    const auto flood = [&](int bw, int bh) {
        uint64_t shown = 0, last = w.m[2]->feed->picture(a) ? w.m[2]->feed->picture(a)->number : 0;
        for (int i = 0; i < 240; ++i) {
            for (int k = 0; k < 6; ++k) {
                ++number;
                const uint8_t body[16] = {a, kScreenLow, static_cast<uint8_t>(number), static_cast<uint8_t>(number >> 8), static_cast<uint8_t>(bw),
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
    CHECK(shown > 0 && shown <= 4 * 60 + 9);
    const uint64_t refused = w.at(2).stats().refused;
    flood(60, 34);  // (High's size in Low's layer)
    CHECK(w.at(2).stats().refused > refused + 100);
    w.run(60 * 6);
    w.settle();
    CHECK(w.error(2, a) < 9);
}

int width(World& w, size_t watcher, uint8_t of) {
    const auto p = w.m[watcher]->feed->picture(of);
    return p ? p->w : 0;
}

int read_size(World& w, size_t of) {
    int x = 0, y = 0;
    return w.m[of]->feed->size(1920, 1080, x, y) ? x : 0;
}

// what goes is the lower of what the two chose, changed while it goes; at most two codings; automatic by the window's size
void test_quality() {
    World w;
    for (const char* n : {"host", "a", "b", "c"}) w.add(n);
    w.px.resize(static_cast<size_t>(1280) * 720 * 4);
    w.kW = 1280, w.kH = 720;
    w.run(60);
    const uint8_t a = w.m[1]->session->member();
    CHECK(w.at(2).adjustable() && w.at(2).sending().quality == ScreenQuality::kAuto);
    w.at(1).share_as(ScreenQuality::kBest);
    w.at(1).offer(true);
    w.run(20);
    CHECK(w.at(2).shared_by(a) && w.at(2).shared_by(a)->most == ScreenQuality::kBest && w.at(2).shared_by(a)->adjustable && !w.at(2).shared_by(a)->smooth);
    w.at(2).watch_as(ScreenQuality::kSaver);
    w.at(2).watch(a, true);
    w.run(90);
    CHECK(width(w, 2, a) == 320 && read_size(w, 1) == 320);
    w.at(2).watch_as(a, ScreenQuality::kBest);
    w.run(90);
    CHECK(width(w, 2, a) == 1280 && read_size(w, 1) == 1280 && w.at(2).watched_as(a) == ScreenQuality::kBest);
    w.settle();
    CHECK(w.error(2, a) < 9);
    const ScreenFlow out = w.at(1).sending(), in = w.at(2).coming(a);
    CHECK(out.quality == ScreenQuality::kBest && out.w == 1280 && out.h == 720 && std::abs(out.per_second - 30) <= 2 && out.kbps > 300 && out.ms > 0);
    CHECK(in.quality == ScreenQuality::kBest && in.w == 1280 && std::abs(in.per_second - 30) <= 2 && in.kbps > 300 && in.loss == 0 && !in.relayed && in.ms > 0);
    // who shares gives less
    w.at(1).share_as(ScreenQuality::kMedium);
    w.run(60);
    CHECK(width(w, 2, a) == 640 && w.at(2).shared_by(a)->most == ScreenQuality::kMedium);
    // and twice as often
    w.at(1).share_as(ScreenQuality::kMedium, true);
    w.run(180);
    CHECK(w.at(2).shared_by(a)->smooth && std::abs(w.at(2).coming(a).per_second - 60) <= 4);
    // three who want three: two codings, the one between gets the least
    w.at(1).share_as(ScreenQuality::kBest);
    w.at(0).watch_as(ScreenQuality::kHigh);
    w.at(3).watch_as(ScreenQuality::kLow);
    w.at(0).watch(a, true);
    w.at(3).watch(a, true);
    w.run(120);
    CHECK(width(w, 2, a) == 1280 && width(w, 0, a) == 480 && width(w, 3, a) == 480);
    w.settle();
    CHECK(w.error(0, a) < 9 && w.error(2, a) < 9 && w.error(3, a) < 9);
    // automatic: the window's size
    w.at(0).watch(a, false);
    w.at(3).watch(a, false);
    w.at(2).watch_as(a, std::nullopt);
    w.at(2).watch_as(ScreenQuality::kAuto);
    for (const auto& [rows, wide] : {std::pair{290, 480}, {400, 640}, {600, 960}, {1000, 1280}, {290, 480}}) {
        w.at(2).shown(a, rows);
        w.run(150);
        CHECK(width(w, 2, a) == wide);
    }
    w.at(2).shown(a, 1000);
    w.run(100);
    CHECK(!w.at(2).small_pictures(a));
}

// a member's line: the host's limit to the internet, and one that loses packets
void test_lines() {
    World w;
    for (const char* n : {"host", "a", "b", "c"}) w.add(n);
    w.px.resize(static_cast<size_t>(1280) * 720 * 4);
    w.kW = 1280, w.kH = 720;
    std::set<uint8_t> near;
    w.at(0).local = [&](uint8_t m) { return near.count(m) != 0; };
    w.run(60);
    w.at(0).share_as(ScreenQuality::kBest);
    w.at(0).offer(true);
    w.run(20);
    for (size_t i = 1; i < 4; ++i) w.at(i).watch_as(ScreenQuality::kBest), w.at(i).watch(kHostMember, true);
    w.run(120);
    CHECK(width(w, 1, kHostMember) == 640 && width(w, 3, kHostMember) == 640);  // (3 x 1500 in 8000: 3 x 3000 were too many)
    w.at(0).upload_limit(12'000);
    w.run(120);
    CHECK(width(w, 1, kHostMember) == 960);
    w.at(0).upload_limit(1'000);
    w.run(180);
    const uint64_t was = w.m[1]->got;
    w.run(180);
    CHECK(width(w, 1, kHostMember) != 0 && width(w, 1, kHostMember) <= 480 && (w.m[1]->got - was) * 8 / 3 < 360'000);
    for (size_t i = 1; i < 4; ++i) near.insert(w.m[i]->session->member());
    w.run(120);
    CHECK(width(w, 1, kHostMember) == 1280);
}

// a line that loses packets: kAuto asks for less, and tries again later
void test_loss() {
    World w;
    for (const char* n : {"host", "a"}) w.add(n);
    w.run(60);
    w.at(0).share_as(ScreenQuality::kBest);
    w.at(0).offer(true);
    w.run(20);
    w.at(1).shown(kHostMember, 400);
    w.at(1).watch(kHostMember, true);
    w.run(120);
    CHECK(width(w, 1, kHostMember) == 640);
    LinkConditions bad;
    bad.loss = 0.2;
    w.net.set_conditions(bad);
    w.run(60 * 12);
    CHECK(width(w, 1, kHostMember) <= 320 && w.at(1).coming(kHostMember).loss > 5);
    w.net.set_conditions({});
    w.run(60 * 45);
    CHECK(width(w, 1, kHostMember) == 640 && w.at(1).coming(kHostMember).loss == 0);
}

// the relay's part, whatever is chosen: small, and more of it when there is one alone
void test_relay_quality() {
    World w;
    for (const char* n : {"host", "a", "b"}) w.add(n);
    bool far = true;
    w.at(0).relayed = [&](uint8_t) { return far; };
    w.run(60);
    const uint8_t a = w.m[1]->session->member();
    w.at(1).share_as(ScreenQuality::kBest);
    w.at(1).offer(true);
    w.run(20);
    w.at(0).watch_as(ScreenQuality::kBest);
    w.at(2).watch_as(ScreenQuality::kBest);
    w.at(0).watch(a, true);
    w.run(240);
    const uint64_t was = w.at(1).stats().bytes_sent;
    w.run(300);
    const uint64_t rate = (w.at(1).stats().bytes_sent - was) * 8 / 5;
    CHECK(width(w, 0, a) == 480 && w.at(0).coming(a).relayed && std::abs(w.at(0).coming(a).per_second - 10) <= 1);
    CHECK(rate > 150'000 && rate < static_cast<uint64_t>(kRelayKbps) * 1050);
    w.at(2).watch(a, true);
    w.run(180);
    const uint64_t all = w.at(1).stats().bytes_sent + w.m[2]->got;
    w.run(300);
    CHECK((w.at(1).stats().bytes_sent + w.m[2]->got - all) * 8 / 5 < static_cast<uint64_t>(kRelayKbps) * 1050 && width(w, 2, a) > 0);
    far = false;
    w.run(200);
    CHECK(width(w, 0, a) == 640 && w.at(0).coming(a).quality == ScreenQuality::kBest && !w.at(0).coming(a).relayed);  // (the screen itself has no more)
}

// members with the first version (engine 0.1.29): their words are shorter, and they know two layers
void test_first_version() {
    const auto message = [](World& w, size_t from, uint8_t to, uint32_t type, const std::vector<uint8_t>& body) {
        w.m[from]->session->send(to, Channel::kReliable, type, body.data(), body.size());
    };
    {  // a guest: watched and watching
        World w;
        for (const char* n : {"host", "a"}) w.add(n);
        w.add("first");
        w.m[2]->share.reset();
        w.first = 2;
        w.run(60);
        const uint8_t a = w.m[1]->session->member(), f = w.m[2]->session->member();
        message(w, 2, kHostMember, 36, {1, 0, 1});
        w.run(10);
        w.at(1).share_as(ScreenQuality::kBest);
        w.at(1).offer(true);
        w.at(0).watch_as(ScreenQuality::kHigh);
        w.run(20);
        w.at(0).watch(a, true);
        message(w, 2, kHostMember, 36, {3, a, 1});
        w.run(120);
        CHECK(w.m[2]->got > 10'000 && w.layers == std::set<uint8_t>{kScreenMain});
        CHECK(w.at(0).coming(a).quality == ScreenQuality::kHigh);
        // theirs: asked for in the first two layers, which its short read takes
        message(w, 2, kHostMember, 36, {2, f, 1});
        w.run(20);
        CHECK(w.at(1).shared_by(f) != nullptr && !w.at(1).shared_by(f)->adjustable);
        w.at(1).watch_as(ScreenQuality::kBest);
        w.at(1).watch(f, true);
        w.run(20);
        CHECK(w.asked.size() >= 5 && w.asked[0] == 2 && (w.asked[1] | w.asked[2] << 8) == kScreenLayers[0].kbps && (w.asked[3] | w.asked[4] << 8) == 0);
    }
    {  // a host
        World w;
        w.add("first");
        w.m[0]->share.reset();
        w.first = 0;
        w.add("a");
        w.run(60);
        const uint8_t a = w.m[1]->session->member();
        w.at(1).share_as(ScreenQuality::kBest);
        w.at(1).offer(true);
        message(w, 0, a, 37, {1, 0});
        w.run(20);
        CHECK(w.at(1).available() && !w.at(1).adjustable());
        CHECK(w.said.size() >= 3 && w.said[0] == 2 && w.said[1] == a && w.said[2] == 1);
        message(w, 0, a, 37, {1, 1, a, 1, 0});
        message(w, 0, a, 37, {2, 88, 2, 0, 0});  // (600 kbit/s of the first layer)
        w.run(120);
        CHECK(w.at(1).shared_by(a) && w.at(1).shared_by(a)->watchers.size() == 1);
        CHECK(w.m[0]->got > 10'000 && w.layers == std::set<uint8_t>{kScreenMain} && w.at(1).sending().w == 480);
    }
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
    if (only.empty() || only == "quality") test_quality();
    if (only.empty() || only == "lines") test_lines();
    if (only.empty() || only == "loss") test_loss();
    if (only.empty() || only == "relay_quality") test_relay_quality();
    if (only.empty() || only == "first") test_first_version();
    if (only.empty() || only == "old") test_old_host();
    return finish("net_screen_share");
}
