// rac::net's LAN server list (lan.h).
#include "lan.h"

#include <algorithm>

namespace rac::net {

namespace {
constexpr size_t kMaxServers = 256;  // more answers than a LAN has: somebody is making them up

EndpointConfig browser_config(const LanBrowserConfig& c) {
    EndpointConfig e;
    e.hello = c.hello;
    e.listen = false;
    e.seed = c.seed;
    return e;
}
}  // namespace

LanBrowser::LanBrowser(std::unique_ptr<Transport> transport, const Address& where, LanBrowserConfig config)
    : endpoint_(std::move(transport), browser_config(config)), where_(where), config_(std::move(config)) {}

void LanBrowser::refresh(uint64_t now) {
    endpoint_.discover(where_, now);
    last_query_ = now;
    queried_ = true;
}

void LanBrowser::update(uint64_t now) {
    if (!queried_ || now - last_query_ >= config_.interval_us) refresh(now);
    endpoint_.update(now);
    Event e;
    while (endpoint_.poll(e)) {
        if (e.kind != Event::Kind::kServerFound) continue;
        auto it = std::find_if(servers_.begin(), servers_.end(), [&](const LanServer& s) { return s.address == e.address; });
        const bool fresh = it == servers_.end();
        if (e.game_id != config_.hello.game_id || (fresh && servers_.size() >= kMaxServers)) continue;
        if (fresh) it = servers_.insert(servers_.end(), LanServer{});
        LanServer before = *it;
        LanServer& s = *it;
        s.address = e.address;
        s.build = std::move(e.build);
        s.protocol_major = e.protocol_major;
        s.protocol_minor = e.protocol_minor;
        s.players = e.peers;
        s.max_players = e.max_peers;
        s.info = std::move(e.data);
        s.rtt_us = now - last_query_;
        s.last_seen_us = now;
        s.compatible = s.protocol_major == kProtocolMajor;
        s.same_build = s.build == config_.hello.build;
        if (fresh || before.build != s.build || before.players != s.players || before.max_players != s.max_players ||
            before.info != s.info || before.protocol_minor != s.protocol_minor || before.rtt_us / 1000 != s.rtt_us / 1000)
            ++revision_;
    }
    const size_t n = servers_.size();
    servers_.erase(std::remove_if(servers_.begin(), servers_.end(),
                                  [&](const LanServer& s) { return now - s.last_seen_us > config_.expiry_us; }),
                   servers_.end());
    if (servers_.size() != n) ++revision_;
}

}  // namespace rac::net
