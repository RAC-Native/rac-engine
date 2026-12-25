// tools/net_play: rac-net-play, a toy game played over the real network by real processes (docs/online.md 9.18): the
// engine's whole online path without any game. A host and its guests meet through LobbyModel (LAN or a direct address),
// start, and play a small deterministic simulation with Lockstep or Rollback, each process with its own scripted inputs.
// Each process writes the simulation's hash after every confirmed tick; the runs agree when every file is the same.
//
//   rac-net-play --host [--port 47100] [--players 2] [--mode lockstep|rollback] [--ticks 300] [--seed 1] [--out file]
//   rac-net-play --join 127.0.0.1[:47100] [--mode ...] [--ticks 300] [--seed 2] [--out file]
//
// Exit status 0: the run ended with every tick played and no desync reported; 1: a desync, a failure to meet, a timeout.
// tests/net runs two of them at once (net_two_process, two_process.cmake) and compares their files.
#include <rac/net/lobby.h>
#include <rac/net/rollback.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

using namespace rac::net;

namespace {

constexpr size_t kInput = 4;

uint64_t now_us() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

// the toy simulation (tests/net/test_rollback.cpp's): positions moved by the inputs, a shared random stream, hits
struct Sim {
    std::vector<int32_t> x, y, hp;
    uint64_t rng = 0x5eed;
    explicit Sim(size_t slots) : x(slots, 0), y(slots, 0), hp(slots, 100) {}
    void step(const uint8_t* in) {
        const size_t n = x.size();
        for (size_t s = 0; s < n; ++s) {
            const uint8_t* p = in + s * kInput;
            x[s] += static_cast<int8_t>(p[0]);
            y[s] += static_cast<int8_t>(p[1]);
            if (p[2] & 1) hp[(rng >> 33) % n] -= 1 + static_cast<int32_t>(s);
            rng = rng * 6364136223846793005ull + 1442695040888963407ull + p[0] * 31u + p[1] * 7u + p[2];
        }
    }
    uint64_t hash() const {
        uint64_t h = 1469598103934665603ull;
        auto mix = [&](uint64_t v) {
            for (int i = 0; i < 8; ++i) h = (h ^ ((v >> (8 * i)) & 0xff)) * 1099511628211ull;
        };
        for (size_t s = 0; s < x.size(); ++s) {
            mix(static_cast<uint32_t>(x[s]));
            mix(static_cast<uint32_t>(y[s]));
            mix(static_cast<uint32_t>(hp[s]));
        }
        mix(rng);
        return h;
    }
};

struct Game final : RollbackGame {
    Sim sim;
    uint32_t tick = 0;
    std::map<uint32_t, uint64_t> after;  // the hash after each tick (the last stepping's: a resimulation replaces it)
    explicit Game(size_t slots) : sim(slots) {}
    void save(std::vector<uint8_t>& out) override {
        out.clear();
        auto put = [&](const void* p, size_t n) {
            const auto* b = static_cast<const uint8_t*>(p);
            out.insert(out.end(), b, b + n);
        };
        put(sim.x.data(), sim.x.size() * 4);
        put(sim.y.data(), sim.y.size() * 4);
        put(sim.hp.data(), sim.hp.size() * 4);
        put(&sim.rng, 8);
        put(&tick, 4);
    }
    void load(const std::vector<uint8_t>& in) override {
        const uint8_t* p = in.data();
        auto get = [&](void* d, size_t n) {
            std::memcpy(d, p, n);
            p += n;
        };
        get(sim.x.data(), sim.x.size() * 4);
        get(sim.y.data(), sim.y.size() * 4);
        get(sim.hp.data(), sim.hp.size() * 4);
        get(&sim.rng, 8);
        get(&tick, 4);
    }
    void step(const uint8_t* inputs) override {
        sim.step(inputs);
        after[tick++] = sim.hash();
    }
    uint64_t hash() override { return sim.hash(); }
};

// a player's scripted input for a tick: changes every six ticks, from the process's seed
void script(uint64_t seed, uint32_t tick, size_t local, uint8_t* out) {
    uint64_t v = (seed * 0x9e3779b97f4a7c15ull) ^ ((tick / 6) * 0xbf58476d1ce4e5b9ull) ^ (local * 0x94d049bb133111ebull);
    v ^= v >> 31;
    v *= 0xd6e9b0b2b7f4c2a5ull;
    v ^= v >> 29;
    for (size_t i = 0; i < kInput; ++i) out[i] = static_cast<uint8_t>(v >> (8 * i));
}

int usage() {
    std::fprintf(stderr,
                 "rac-net-play --host [--port P] [--players N] | --join ADDRESS[:PORT]\n"
                 "             [--mode lockstep|rollback] [--ticks T] [--seed S] [--out FILE] [--timeout SECONDS] [--local]\n");
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    bool host = false, local = false;
    std::string join, out_path, mode = "lockstep";
    uint16_t port = kDefaultHostPort;
    size_t players = 2;
    uint32_t ticks = 300;
    uint64_t seed = 1;
    int timeout_s = 60;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--host") host = true;
        else if (a == "--local") local = true;  // (127.0.0.1 alone)
        else if (a == "--join") join = next();
        else if (a == "--port") port = static_cast<uint16_t>(std::atoi(next()));
        else if (a == "--players") players = static_cast<size_t>(std::atoi(next()));
        else if (a == "--mode") mode = next();
        else if (a == "--ticks") ticks = static_cast<uint32_t>(std::atoi(next()));
        else if (a == "--seed") seed = std::strtoull(next(), nullptr, 10);
        else if (a == "--out") out_path = next();
        else if (a == "--timeout") timeout_s = std::atoi(next());
        else return usage();
    }
    if (host == !join.empty() || (mode != "lockstep" && mode != "rollback") || players < 1 || ticks == 0) return usage();
    const char* who = host ? "host" : "guest";

    LobbyConfig lc;
    lc.hello.game_id = 0x7e57;
    lc.hello.build = "rac-net-play";
    lc.hello.capabilities = {{"sim:toy-1", 1, true}, {kCapabilityLockstep, 1, true}};
    lc.host_port = port;
    if (local) lc.open = [](uint16_t p) -> std::unique_ptr<Transport> { return UdpTransport::open_local(p); };
    LobbyModel lobby(lc);
    const uint64_t t0 = now_us();
    auto expired = [&] { return now_us() - t0 > static_cast<uint64_t>(timeout_s) * 1'000'000u; };
    if (host) {
        HostOptions o;
        o.local_names = {"host"};
        o.name = "rac-net-play";
        o.max_players = static_cast<uint8_t>(std::max<size_t>(players, 2));
        o.relay = false;
        lobby.host(o, now_us());
    } else {
        std::string err;
        const Address at = UdpTransport::resolve(join, port, &err);
        if (at.family == Address::Family::kNone) {
            std::fprintf(stderr, "[%s] cannot resolve %s: %s\n", who, join.c_str(), err.c_str());
            return 1;
        }
        lobby.join_address(at, {"guest"}, now_us());
    }
    // the lobby: ready at once; the host starts when `players` are in and ready
    bool ready = false;
    while (lobby.state() != LobbyState::kRunning) {
        if (expired() || lobby.state() == LobbyState::kEnded) {
            std::fprintf(stderr, "[%s] the lobby did not start (%s)\n", who, lobby.state() == LobbyState::kEnded ? lobby.end().detail.c_str() : "timeout");
            return 1;
        }
        lobby.update(now_us());
        SessionEvent e;
        while (lobby.poll(e)) {
        }
        const bool in = lobby.state() == LobbyState::kHosting || lobby.state() == LobbyState::kLobby;
        if (in && !ready) ready = lobby.set_ready(true);
        if (host && in) {
            size_t r = 0;
            for (const LobbyRow& row : lobby.rows()) r += row.ready ? 1 : 0;
            if (lobby.rows().size() >= players && r == lobby.rows().size()) lobby.start(42);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    Session& session = *lobby.session();
    const size_t slots = session.roster().players.size();
    std::fprintf(stderr, "[%s] started: %zu players, %s\n", who, slots, mode.c_str());  // (stderr: two_process.cmake pipes stdout)

    Game game(slots);
    uint64_t desyncs = 0;
    std::vector<uint8_t> mine;
    auto submit = [&](auto& net) {
        mine.assign(net.local_count() * kInput, 0);
        for (size_t l = 0; l < net.local_count(); ++l) script(seed, net.input_tick(), l, mine.data() + l * kInput);
        net.submit(mine.data());
    };
    uint32_t done = 0;  // ticks confirmed (lockstep: played)
    uint64_t linger_until = 0;
    std::unique_ptr<Lockstep> ls;
    std::unique_ptr<Rollback> rb;
    if (mode == "lockstep") {
        LockstepConfig c;
        c.input_size = kInput;
        c.delay = 3;
        c.checksum_interval = 30;
        ls = std::make_unique<Lockstep>(session, c);
    } else {
        RollbackConfig c;
        c.input_size = kInput;
        c.delay = 1;
        c.checksum_interval = 30;
        rb = std::make_unique<Rollback>(session, game, c);
    }
    uint64_t next_tick_us = now_us();
    bool host_gone = false;
    while (!expired()) {
        const uint64_t now = now_us();
        if (ls) {
            ls->update(now);
            if (ls->needs_input()) submit(*ls);
            std::vector<uint8_t> all;
            while (ls->tick() < ticks && ls->advance(all)) {
                const uint32_t t = ls->tick() - 1;
                game.step(all.data());
                if (ls->checksum_due(t)) ls->report_checksum(t, game.hash());
            }
            done = ls->tick();
        } else {
            rb->update(now);
            while (rb->needs_input()) submit(*rb);
            if (now >= next_tick_us) {  // (rollback steps on the clock: 60 ticks a second)
                next_tick_us += 16'667;
                for (int k = rb->steps(now); k > 0 && rb->tick() < ticks + 8; --k) rb->advance();
            }
            done = std::min({rb->confirmed(), rb->tick(), ticks});  // (a confirmed tick's hash: once stepped with every real input)
        }
        uint32_t t = 0;
        uint8_t m = 0;
        while (ls ? ls->poll_desync(t, m) : rb->poll_desync(t, m)) {
            ++desyncs;
            std::fprintf(stderr, "[%s] desync at tick %u, member %u\n", who, t, m);
        }
        SessionEvent e;
        while (ls ? ls->poll(e) : rb->poll(e))
            if (e.kind == SessionEvent::Kind::kEnded) host_gone = true;
        if (host_gone) break;
        if (done >= ticks && linger_until == 0) linger_until = now + 2'000'000;  // (the others may still need this machine)
        if (linger_until && now >= linger_until) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    session.leave(now_us());
    if (!out_path.empty()) {
        FILE* f = std::fopen(out_path.c_str(), "w");
        if (!f) return 1;
        for (uint32_t t = 0; t < std::min(done, ticks); ++t) std::fprintf(f, "%u %016llx\n", t, static_cast<unsigned long long>(game.after[t]));
        std::fclose(f);
    }
    std::fprintf(stderr, "[%s] %u of %u ticks, desyncs %llu", who, std::min(done, ticks), ticks, static_cast<unsigned long long>(desyncs));
    if (rb) std::fprintf(stderr, ", rollbacks %llu, resimulated %llu", static_cast<unsigned long long>(rb->stats().rollbacks), static_cast<unsigned long long>(rb->stats().resimulated));
    std::fprintf(stderr, "\n");
    return done >= ticks && desyncs == 0 ? 0 : 1;
}
