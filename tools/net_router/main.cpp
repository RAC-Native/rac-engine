// rac-net-router: the player's router asked for a port, by hand (docs/online.md 9.33; router_check.py runs it and looks at
// the router from both sides). It holds the port until its input ends or a line comes, then closes it as a game does on exit.
//   rac-net-router PORT
#include <rac/net/portmap.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

using namespace rac::net;

int main(int argc, char** argv) {
    const int port = argc == 2 ? std::atoi(argv[1]) : 0;
    if (port < 1024 || port > 65535) {
        std::fprintf(stderr, "rac-net-router PORT (1024 .. 65535)\n");
        return 2;
    }
    PortMapConfig c;
    c.port = static_cast<uint16_t>(port);
    const auto mapper = open_port_mapper(c);
    if (!mapper) return std::printf("none not on this platform\n"), 1;
    PortMapResult r;
    while ((r = mapper->result()).state == PortMapResult::State::kSearching) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const bool open = r.state == PortMapResult::State::kOpen;
    if (open) std::printf("open %u %s\n", r.external.port, r.detail.c_str());
    else std::printf("none %s\n", r.detail.c_str());
    std::fflush(stdout);
    if (open) std::getchar();
    return open ? 0 : 1;
}
