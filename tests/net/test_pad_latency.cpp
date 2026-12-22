// Fixed 60 Hz simulation, 1 ms transport pump. Compare the original 15-byte
// pad stream with a reliable profile edit followed by a numbered input.
// Also build this file against the engine pinned by the game baseline.
#include <rac/net/lockstep.h>
#include <rac/net/pad_record.h>
#include <rac/net/protocol.h>
#include <algorithm>
#include <array>
#include <memory>
#include "check.h"

using namespace rac::net;
namespace {
constexpr unsigned frames = 1800;
struct Peer {
    std::unique_ptr<Session> session;
    std::unique_ptr<Lockstep> ls;
    std::vector<uint8_t> held;
    unsigned seen = 0, applied = 0, stalls = 0, longest = 0, gap = 0, lead = 0;
};
struct Result {
    unsigned stalls = 0, longest = 0, lead = 0;
};
Result run(unsigned rtt, size_t bytes, bool edits) {
    LoopbackNetwork net(1234);
    std::array<Peer, 3> peers{};
    uint64_t now = 1000000;
    for (unsigned i = 0; i < peers.size(); ++i) {
        SessionConfig c;
        c.endpoint.hello.game_id = 4;
        c.endpoint.hello.build = "latency";
        c.endpoint.hello.capabilities = {{kCapabilityLockstep, 1, true}};
        c.endpoint.seed = i + 1;
        c.local_names = {std::to_string(i)};
        if (i == 2) c.local_names.push_back("split");
        peers[i].session = i ? Session::join(net.create(), c, peers[0].session->endpoint().transport().local_address(), now)
                             : Session::host(net.create(), c);
    }
    for (int i = 0; i < 120; ++i) {
        net.set_time(now += 16667);
        if (i == 80) CHECK(peers[0].session->start(7));
        for (auto& p : peers) {
            if (i == 40) p.session->set_ready(true);
            p.session->update(now);
            SessionEvent e;
            while (p.session->poll(e)) {}
        }
    }
    LockstepConfig cfg;
    cfg.input_size = bytes;
    cfg.delay = 3;
    cfg.max_lead = 6;
    cfg.capacity = 4;
    cfg.checksum_interval = 60;
    cfg.send_at_once = true;
    for (auto& p : peers) {
        p.ls = std::make_unique<Lockstep>(*p.session, cfg);
        CHECK(p.ls->valid() && p.ls->slot_count() == 4);
    }
    net.set_conditions({rtt * 500u, 0, 0, 0});
    const auto start = now;
    constexpr auto type = kFirstGameMessageType;
    std::array<unsigned, 6> applied_at{};
    for (unsigned frame = 0; frame < frames; ++frame) {
        const auto due = start + (frame + 1) * 1000000ull / 60;
        do {
            now = std::min<uint64_t>(now + 1000, due);
            net.set_time(now);
            for (auto& p : peers) {
                p.ls->update(now);
                SessionEvent e;
                while (p.ls->poll(e)) {
                    if (e.kind != SessionEvent::Kind::kMessage || e.type != type) continue;
                    if (p.session->is_host()) {
                        CHECK(e.data.size() == 30);
                        e.data.resize(45);
                        CHECK(p.session->send(kAllMembers, Channel::kReliable, type, e.data.data(), e.data.size()));
                    }
                    CHECK(e.data.size() == 45);
                    ++p.seen;
                }
            }
        } while (now < due);
        if (edits && frame % 300 == 100) {
            uint8_t change[30]{};
            CHECK(peers[1].session->send(kHostMember, Channel::kReliable, type, change, sizeof change));
        }
        for (auto& p : peers) {
            p.lead = std::max(p.lead, p.ls->lead());
            for (int n = 0; n < 2 && p.ls->needs_input(); ++n) {
                std::vector<uint8_t> in(bytes * p.ls->local_count());
                in[0] = static_cast<uint8_t>(p.ls->input_tick());
                if (p.session->is_host()) in[6] = static_cast<uint8_t>(p.seen << 2);
                CHECK(p.ls->submit(in.data()));
            }
            if ((p.held.empty() && !p.ls->advance(p.held)) || (p.held[6] >> 2) > p.seen) {
                ++p.stalls;
                p.longest = std::max(p.longest, ++p.gap);
                continue;
            }
            p.gap = 0;
            const auto tick = p.ls->tick() - 1;
            if (p.applied != unsigned(p.held[6] >> 2)) {
                auto& at = applied_at.at(p.applied++);
                if (!at) at = tick;
                CHECK(at == tick);
            }
            if (p.ls->checksum_due(tick)) p.ls->report_checksum(tick, tick);
            p.held.clear();
        }
    }
    Result result;
    for (auto& p : peers) {
        CHECK(p.applied == (edits ? 6u : 0u));
        CHECK(!p.session->ended() && p.ls->tick() > frames / 2);
        result.stalls += p.stalls;
        result.longest = std::max(result.longest, p.longest);
        result.lead = std::max(result.lead, p.lead);
    }
    std::printf("%u ms %s: ticks/message=%zu stalls=%u longest=%u max_lead=%u\n", rtt, edits ? "edits" : "dev",
                (kMaxMessageSize - 10) / (4 * bytes), result.stalls, result.longest, result.lead);
    return result;
}
}
int main() {
    static_assert((kMaxMessageSize - 10) / (4 * kPadRecordSize) >= 16);
    for (unsigned rtt : {60, 90, 110}) {
        const auto dev = run(rtt, 15, false);
        const auto changed = run(rtt, kPadRecordSize, true);
        // Fixed bounds measured with cd11498 (the engine in game dev 83cc47a5).
        // Keep a regression affecting both arms from passing by comparison.
        const Result baseline = rtt == 60 ? Result{76, 1, 4} : rtt == 90 ? Result{201, 3, 6} : Result{828, 4, 6};
        CHECK(changed.stalls <= baseline.stalls && changed.longest <= baseline.longest && changed.lead <= baseline.lead);
        CHECK(changed.stalls <= dev.stalls && changed.longest <= dev.longest && changed.lead <= dev.lead);
    }
    return finish("pad_latency");
}
