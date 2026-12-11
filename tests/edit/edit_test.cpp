// rac::edit with a stand-in game: the clock's frames, and the link's lines through a real socket on 127.0.0.1.
#include <rac/edit/edit_link.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

static int g_failed = 0;
#define CHECK(c)                                                         \
    do {                                                                 \
        if (!(c)) {                                                      \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);     \
            ++g_failed;                                                  \
        }                                                                \
    } while (0)

// a stand-in game: `frame` game frames run; each host frame it would run `wanted`
struct Game {
    std::uint64_t frame = 0;
    rac::edit::Clock clock;
    int stops = 0;
    void host_frame(int wanted) {
        const int k = clock.steps(wanted, frame);
        frame += static_cast<std::uint64_t>(k);
        if (clock.ran(k, frame)) ++stops;
    }
};

static void clock_tests() {
    Game g;
    for (int i = 0; i < 10; ++i) g.host_frame(1);
    CHECK(g.frame == 0 && g.clock.paused());  // (paused at the start: no frame runs)
    g.clock.step(3);
    for (int i = 0; i < 10; ++i) g.host_frame(4);  // (one a host frame while stepping, whatever the game would run)
    CHECK(g.frame == 3 && g.stops == 1);
    g.clock.play();
    for (int i = 0; i < 5; ++i) g.host_frame(2);
    CHECK(g.frame == 13 && g.stops == 1);
    g.clock.play_until(20);
    for (int i = 0; i < 10; ++i) g.host_frame(3);  // (13, 16, 19, 20: never past it)
    CHECK(g.frame == 20 && g.stops == 2 && g.clock.paused());
    g.clock.play_until(10);  // (already past: held, and it does not stop again)
    g.host_frame(1);
    CHECK(g.frame == 20);
    g.clock.pause();
    g.clock.step(2);
    g.clock.pause();  // (a pause drops the steps left)
    g.host_frame(1);
    CHECK(g.frame == 20);
}

static int connect_to(std::uint16_t port) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) return -1;
    return fd;
}

static std::string read_line(int fd) {
    std::string s;
    char c;
    while (::recv(fd, &c, 1, 0) == 1 && c != '\n') s += c;
    return s;
}

static void link_tests() {
    rac::edit::Link link;
    std::string why;
    CHECK(link.open(0, why));
    CHECK(link.port() != 0);
    const std::uint16_t port = link.port();
    std::vector<std::string> got;
    std::string a1, a2, ev;
    std::thread editor([&] {
        const int fd = connect_to(port);
        CHECK(fd >= 0);
        const std::string two = "hello\r\nstep 3\n";  // (two lines in one write, one with \r\n)
        ::send(fd, two.data(), two.size(), 0);
        a1 = read_line(fd);
        a2 = read_line(fd);
        const std::string half = "ent";  // (a line in two writes)
        ::send(fd, half.data(), half.size(), 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        ::send(fd, "ities\n", 6, 0);
        ev = read_line(fd);
        read_line(fd);
        ::close(fd);
    });
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < until && got.size() < 3) {
        link.poll([&](int client, const std::string& line) {
            got.push_back(line);
            if (line == "entities") link.broadcast("event");  // (an event and then the answer, in that order)
            return "ok " + std::to_string(client) + " " + line;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    editor.join();
    CHECK(got.size() == 3 && got[0] == "hello" && got[1] == "step 3" && got[2] == "entities");
    CHECK(a1 == "ok 1 hello" && a2 == "ok 1 step 3" && ev == "event");
    // the client gone: the link forgets it
    for (int i = 0; i < 50 && link.clients() > 0; ++i) {
        link.poll([](int, const std::string&) { return std::string(); });
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(link.clients() == 0);
    // a second link on the same port is refused, and says why
    rac::edit::Link other;
    CHECK(!other.open(port, why) && !why.empty());
    link.close();
    CHECK(!link.is_open());
}

int main() {
    clock_tests();
    link_tests();
    std::printf(g_failed == 0 ? "edit: all passed\n" : "edit: %d failed\n", g_failed);
    return g_failed == 0 ? 0 : 1;
}
