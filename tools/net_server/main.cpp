// rac-net-server: rac::net's headless server (docs/online.md section 9.14). Two jobs, one per run:
//   --relay       a relay (relay.h): session codes and forwarding for players who cannot reach each other
//   --dedicated   a dedicated host (dedicated.h) for one game: a lobby on the LAN and the internet, games started when
//                 everyone is ready, lockstep's host side; optionally reached through a relay (--via-relay) instead of an
//                 open port
// It logs a line per event to stdout and stops on Ctrl-C / SIGTERM.
#include <rac/net/code.h>
#include <rac/net/dedicated.h>
#include <rac/net/relay.h>
#include <rac/net/transport.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <thread>

using namespace rac::net;

namespace {

std::atomic<bool> g_stop{false};
void on_signal(int) { g_stop = true; }

uint64_t now_us() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

void say(const std::string& line) {
    const std::time_t t = std::time(nullptr);
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", std::localtime(&t));
    std::printf("%s %s\n", stamp, line.c_str());
    std::fflush(stdout);
}

void usage() {
    std::printf(
        "rac-net-server --relay [--port N]\n"
        "rac-net-server --dedicated --game-id N --sim ID [options]\n"
        "  --port N             UDP port (default: 47110 relay, 47100 dedicated)\n"
        "  --ipv6               a dual-stack socket (IPv4 and IPv6)\n"
        "dedicated:\n"
        "  --game-id N          the game's id (its description's RAC_GAME_ID, or a mod's number)\n"
        "  --sim ID             the simulation's id: only builds requiring the same sim:ID can join\n"
        "  --build TEXT         shown to players (default rac-net-server)\n"
        "  --name TEXT          the server's name on the LAN list (its info)\n"
        "  --min-players N      players needed to start (default 2)\n"
        "  --max-players N      (default 4, at most 64)\n"
        "  --input-size N       bytes of input per player per tick, the game's (default 16)\n"
        "  --delay N            lockstep's input delay in ticks (default 3)\n"
        "  --checksum N         ticks between desync checks (default 60, 0: none)\n"
        "  --start-delay MS     everyone ready this long: the game starts (default 2000)\n"
        "  --via-relay ADDR     register with a relay (\"1.2.3.4:47110\") and print the code instead of listening openly\n");
}

bool number(const char* s, unsigned long max, unsigned long& out) {
    char* end = nullptr;
    out = std::strtoul(s, &end, 10);
    return s[0] && end && !*end && out <= max;
}

int run_relay(uint16_t port, bool ipv6) {
    std::string err;
    auto t = UdpTransport::open(port, ipv6, &err);
    if (!t) {
        say("cannot open port " + std::to_string(port) + ": " + err);
        return 1;
    }
    RelayConfig config;
    config.max_per_source = 64;  // one address cannot take the whole table
    RelayServer relay(std::move(t), config);
    if (!relay.valid()) {
        say("the system's random source failed");
        return 1;
    }
    say("relay on port " + std::to_string(port));
    uint64_t last = now_us();
    while (!g_stop) {
        const uint64_t now = now_us();
        relay.update(now);
        if (now - last >= 60'000'000) {
            last = now;
            say("sessions " + std::to_string(relay.sessions()) + ", clients " + std::to_string(relay.clients()) +
                ", forwarded " + std::to_string(relay.forwarded()) + ", rejected " + std::to_string(relay.rejected()));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    say("stopped");
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    bool relay = false, dedicated = false, ipv6 = false;
    unsigned long port = 0, game = 0, min_players = 2, max_players = 4, input = 16, delay = 3, checksum = 60, start = 2000;
    std::string sim, build = "rac-net-server", name, via;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const char* v = i + 1 < argc ? argv[i + 1] : nullptr;
        auto num = [&](unsigned long max, unsigned long& out) {
            if (!v || !number(v, max, out)) {
                std::fprintf(stderr, "%s: a number up to %lu\n", a.c_str(), max);
                std::exit(2);
            }
            ++i;
        };
        auto text = [&](std::string& out) {
            if (!v) {
                std::fprintf(stderr, "%s: a value\n", a.c_str());
                std::exit(2);
            }
            out = v;
            ++i;
        };
        if (a == "--relay") relay = true;
        else if (a == "--dedicated") dedicated = true;
        else if (a == "--ipv6") ipv6 = true;
        else if (a == "--port") num(65535, port);
        else if (a == "--game-id") num(0xffffffffUL, game);
        else if (a == "--sim") text(sim);
        else if (a == "--build") text(build);
        else if (a == "--name") text(name);
        else if (a == "--min-players") num(kMaxPlayers, min_players);
        else if (a == "--max-players") num(kMaxPlayers, max_players);
        else if (a == "--input-size") num(255, input);
        else if (a == "--delay") num(60, delay);
        else if (a == "--checksum") num(100000, checksum);
        else if (a == "--start-delay") num(600000, start);
        else if (a == "--via-relay") text(via);
        else if (a == "--help" || a == "-h") {
            usage();
            return 0;
        } else {
            std::fprintf(stderr, "unknown option %s (--help)\n", a.c_str());
            return 2;
        }
    }
    if (relay == dedicated) {
        usage();
        return 2;
    }
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    if (relay) return run_relay(static_cast<uint16_t>(port ? port : 47110), ipv6);

    if (!game || sim.empty() || !input || !min_players || min_players > max_players) {
        std::fprintf(stderr, "--dedicated needs --game-id, --sim, an input size, and min-players <= max-players\n");
        return 2;
    }
    Address relay_at;
    if (!via.empty()) {
        relay_at = Address::parse(via);
        if (relay_at.family == Address::Family::kNone) {
            std::fprintf(stderr, "--via-relay: not an address: %s\n", via.c_str());
            return 2;
        }
    }
    DedicatedConfig dc;
    dc.session.endpoint.hello.game_id = static_cast<uint32_t>(game);
    dc.session.endpoint.hello.build = build;
    dc.session.endpoint.hello.capabilities = {{kCapabilityLockstep, 1, true}, {"sim:" + sim, 1, true}};
    dc.session.endpoint.info.assign(name.begin(), name.begin() + std::min(name.size(), kMaxInfoSize));
    dc.session.max_players = static_cast<uint8_t>(max_players);
    dc.lockstep.input_size = input;
    dc.lockstep.delay = static_cast<uint32_t>(delay);
    dc.lockstep.checksum_interval = static_cast<uint32_t>(checksum);
    dc.min_players = static_cast<uint8_t>(min_players);
    dc.start_delay_us = static_cast<uint64_t>(start) * 1000;
    const uint16_t p = static_cast<uint16_t>(port ? port : (via.empty() ? 47100 : 0));
    RelayTransport* relayed = nullptr;  // (the current lobby's, to print its code)
    dc.open = [&]() -> std::unique_ptr<Transport> {
        std::string err;
        auto t = UdpTransport::open(p, ipv6, &err);
        if (!t) {
            say("cannot open port " + std::to_string(p) + ": " + err);
            return nullptr;
        }
        if (via.empty()) return t;
        auto r = RelayTransport::host(std::move(t), relay_at);
        relayed = r.get();
        return r;
    };
    DedicatedHost host(dc);
    say("dedicated host for game " + std::to_string(game) + ", sim:" + sim + ", " + std::to_string(min_players) + ".." +
        std::to_string(max_players) + " players");
    const RelayTransport* shown = nullptr;  // (the lobby whose code was printed)
    while (!g_stop && host.state() != DedicatedHost::State::kFailed) {
        const uint64_t now = now_us();
        host.update(now);
        std::string line;
        while (host.poll_log(line)) say(line);
        if (relayed && relayed->failed()) {
            say("the relay does not answer: stopping");
            break;
        }
        if (relayed && relayed->ready() && relayed != shown) {  // (each lobby registers anew: a new code)
            shown = relayed;
            const HostKey key = host.session()->endpoint().host_key();
            say("session code " + format_code(relayed->code(), via) + " (players type it in Join with code)");
            say("or, to copy, with this host's key: " + format_code(relayed->code(), via, &key));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    say(host.state() == DedicatedHost::State::kFailed ? "failed: " + host.error() : "stopped");
    return host.state() == DedicatedHost::State::kFailed ? 1 : 0;
}
