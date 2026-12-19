// rac/net/lan.h on the simulated network: the list finds this game's servers and not another game's, shows their players,
// info and round trip, tells a build or protocol it cannot join, follows a server's players, and drops a server gone quiet.
#include <rac/net/lan.h>

#include <memory>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;

EndpointConfig server(uint32_t game, std::string build, std::vector<uint8_t> info, uint64_t seed) {
    EndpointConfig c;
    c.hello.game_id = game;
    c.hello.build = std::move(build);
    c.listen = true;
    c.info = std::move(info);
    c.max_peers = 8;
    c.seed = seed;
    return c;
}

const LanServer* find(const LanBrowser& b, const Address& a) {
    for (const auto& s : b.servers())
        if (s.address == a) return &s;
    return nullptr;
}

void test_browser() {
    LoopbackNetwork net(21);
    LinkConditions lc;
    lc.latency_us = 10'000;
    net.set_conditions(lc);
    uint64_t now = 1'000'000;
    auto s1 = std::make_unique<Endpoint>(net.create(), server(4, "b1", {'A', 'r', 'e', 'n', 'a'}, 1));
    auto s2 = std::make_unique<Endpoint>(net.create(), server(4, "b2", {'S', 'i', 'e', 'g', 'e'}, 2));
    auto other = std::make_unique<Endpoint>(net.create(), server(5, "b1", {}, 3));
    const Address a1 = s1->transport().local_address(), a2 = s2->transport().local_address();
    LanBrowserConfig bc;
    bc.hello.game_id = 4;
    bc.hello.build = "b1";
    bc.seed = 4;
    LanBrowser lan(net.create(), LoopbackNetwork::broadcast(), bc);
    CHECK(lan.valid());
    std::vector<Endpoint*> servers{s1.get(), s2.get(), other.get()};
    auto step = [&](int n) {
        for (int i = 0; i < n; ++i) {
            now += kStep;
            net.set_time(now);
            for (Endpoint* s : servers) {
                if (!s) continue;
                s->update(now);
                Event e;
                while (s->poll(e)) {}
            }
            lan.update(now);
        }
    };
    step(5);
    CHECK(lan.servers().size() == 2);  // (not the other game's)
    const LanServer* x = find(lan, a1);
    const LanServer* y = find(lan, a2);
    CHECK(x && y);
    if (x && y) {
        CHECK(x->info == std::vector<uint8_t>({'A', 'r', 'e', 'n', 'a'}) && x->max_players == 8 && x->players == 0);
        CHECK(x->compatible && x->same_build);
        CHECK(y->compatible && !y->same_build);
        CHECK(x->rtt_us >= 20'000 && x->rtt_us < 60'000);  // (two 10 ms legs and a frame or two)
        CHECK(!x->full());
    }

    // a client connects to s1: the list follows its count at the next query
    EndpointConfig cc;
    cc.hello.game_id = 4;
    cc.hello.build = "b1";
    cc.seed = 5;
    auto client = std::make_unique<Endpoint>(net.create(), cc);
    client->connect(a1, now);
    servers.push_back(client.get());
    const uint64_t rev = lan.revision();
    step(90);  // (1.5 s: a query after the connection)
    x = find(lan, a1);
    CHECK(x && x->players == 1);
    CHECK(lan.revision() != rev);

    // s2 goes away: dropped after the expiry, s1 stays
    servers[1] = nullptr;
    s2.reset();
    step(60 * 5);
    CHECK(lan.servers().size() == 1 && find(lan, a1) && !find(lan, a2));
}

}  // namespace

int main() {
    test_browser();
    return finish("net_lan");
}
