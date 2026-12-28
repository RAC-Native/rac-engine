// rac::edit with a stand-in game: the clock's frames, and the link's lines through a real socket on 127.0.0.1.
#include <rac/edit/edit_link.h>
#include <rac/edit/edit_overlay.h>

#if !defined(_WIN32)
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <chrono>
#include <cmath>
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

#if defined(_WIN32)
// (no link there yet: it says so, and a game that asks for one goes on)
static void link_tests() {
    rac::edit::Link link;
    std::string why;
    CHECK(!link.open(0, why) && !why.empty() && !link.is_open() && link.clients() == 0);
    link.poll([](int, const std::string&) { return std::string("ok"); });
    link.broadcast("event");
    link.close();
}
static void client_tests() {}
#else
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
        const std::string two = link.token() + "\nhello\r\nstep 3\n";  // (two lines in one write, one with \r\n)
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

// Who the link listens to, and what a client that goes, floods or sleeps does to the others
static void client_tests() {
    rac::edit::Link link;
    std::string why;
    CHECK(link.open(0, why));
    const std::string token = link.token();
    CHECK(token.size() == 32);
    std::vector<std::string> got;
    auto on_line = [&](int, const std::string& line) {
        got.push_back(line);
        if (line == "all") link.broadcast("event");
        if (line == "bye") link.close();
        return "ok " + line;
    };
    auto say = [](int fd, const std::string& s) { CHECK(::send(fd, s.data(), s.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(s.size())); };
    auto polls = [&](int n) {
        for (int i = 0; i < n; ++i) {
            link.poll(on_line);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    };
    // a web page's request, its body a command; another token; a line too long to be one; one command, then the token
    for (const std::string& s : {std::string("POST / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\nquit\n"), std::string(32, '0') + "\nquit\n",
                                 std::string(5000, 'x'), "quit\n" + token + "\nquit\n"}) {
        const int fd = connect_to(link.port());
        say(fd, s);
        polls(5);
        CHECK(got.empty() && link.clients() == 0 && read_line(fd).empty());
        ::close(fd);
    }
    // the token in two parts; then each open has its own
    const int a = connect_to(link.port());
    say(a, token.substr(0, 10));
    polls(3);
    CHECK(link.clients() == 0);
    say(a, token.substr(10) + "\none\n");
    polls(3);
    CHECK(got.size() == 1 && got[0] == "one" && read_line(a) == "ok one" && link.clients() == 1);
    // three clients, the first and the last gone (reset, so that a write to them fails), while the second's line tells everybody
    const int first = connect_to(link.port());
    polls(2);
    say(first, token + "\n");
    polls(2);
    const int b = connect_to(link.port()), c = connect_to(link.port());
    say(b, token + "\n");
    say(c, token + "\n");
    polls(3);
    CHECK(link.clients() == 4);
    const linger now{1, 0};
    for (const int gone : {a, c}) ::setsockopt(gone, SOL_SOCKET, SO_LINGER, &now, sizeof now);
    got.clear();
    say(first, "all\nafter\n");
    link.poll([&](int id, const std::string& line) {
        if (line == "all") ::close(a), ::close(c);  // (they go in the middle of it)
        return on_line(id, line);
    });
    CHECK(got.size() == 2 && got[1] == "after");
    CHECK(read_line(first) == "event" && read_line(first) == "ok all" && read_line(first) == "ok after");
    CHECK(read_line(b) == "event");
    polls(2);
    CHECK(link.clients() == 2);
    // 2 MB with no end of line
    std::thread flood([&] {
        const std::string mb(1 << 20, 'x');
        for (int i = 0; i < 2; ++i) ::send(b, mb.data(), mb.size(), MSG_NOSIGNAL);
    });
    for (int i = 0; i < 2000 && link.clients() == 2; ++i) polls(1);
    CHECK(link.clients() == 1);
    flood.join();
    ::close(b);
    // a client that reads nothing: the game goes on without it
    const auto t0 = std::chrono::steady_clock::now();
    link.broadcast(std::string(64 << 20, 'y'));
    CHECK(link.clients() == 0 && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(10));
    ::close(first);
    // closed from on_line, the rest of the client's lines unheard
    const int d = connect_to(link.port());
    say(d, token + "\nbye\nmore\n");
    got.clear();
    polls(3);
    CHECK(got.size() == 1 && !link.is_open() && link.clients() == 0);
    ::close(d);
    CHECK(link.open(0, why) && link.token() != token);
}
#endif

// The overlay: a view looking down +x from the origin (GL: the view's -z), 90 degrees across, on a 200 x 100 picture
static void overlay_tests() {
    // view: x_view = -y, y_view = z, z_view = -x; projection: 90 degrees vertical, aspect 2, near 0.1, far 100
    const double n = 0.1, f = 100.0;
    const double sx = 1.0 / 2.0, sy = 1.0;  // (1 / (aspect tan 45), 1 / tan 45)
    float m[16] = {};
    // columns of proj * view: world x -> clip (0, 0, -(f+n)/(f-n) * -1 ..): built row by row
    // clip.x = sx * (-y); clip.y = sy * z; clip.z = -(f+n)/(f-n) * (-x) - 2fn/(f-n); clip.w = x
    m[4 + 0] = static_cast<float>(-sx);                 // (y -> clip x)
    m[8 + 1] = static_cast<float>(sy);                  // (z -> clip y)
    m[0 + 2] = static_cast<float>((f + n) / (f - n));   // (x -> clip z)
    m[12 + 2] = static_cast<float>(-2.0 * f * n / (f - n));
    m[0 + 3] = 1.0f;                                    // (x -> clip w)
    const float rect[4] = {0, 0, 200, 100};
    rac::edit::Overlay o;
    o.begin(m, rect, 200, 100);
    float x = 0, y = 0;
    const float ahead[3] = {10, 0, 0}, behind[3] = {-10, 0, 0}, up_left[3] = {10, 10, 10};
    CHECK(o.project(ahead, x, y) && std::fabs(x - 100) < 1e-3f && std::fabs(y - 50) < 1e-3f);
    CHECK(o.project(up_left, x, y) && std::fabs(x - 50) < 1e-3f && std::fabs(y - 0) < 1e-3f);  // (+y is left, +z up)
    CHECK(!o.project(behind, x, y) && std::fabs(o.depth(ahead) - 10) < 1e-3f);
    // a line from behind the view to ahead of it: only its part in front, ending at the picture's centre
    o.line(behind, ahead, 0xffffffffu);
    CHECK(o.segments().size() == 1);
    // a line wholly behind: nothing
    const float behind2[3] = {-5, 1, 1};
    o.line(behind, behind2, 0xffffffffu);
    CHECK(o.segments().size() == 1);
    // a line leaving the picture: cut at its edge
    o.clear();
    const float a[3] = {10, 0, 0}, b[3] = {10, -40, 0};  // (to the right, past x = 200)
    o.line(a, b, 0xffffffffu, 3.0f);
    CHECK(o.segments().size() == 1 && std::fabs(o.segments()[0].x1 - 200) < 1e-3f && std::fabs(o.segments()[0].y1 - 50) < 1e-3f &&
          o.segments()[0].width == 3.0f);
    // a box ahead: its 12 edges, all on the picture
    o.clear();
    const float lo[3] = {9, -1, -1}, hi[3] = {11, 1, 1};
    o.box(lo, hi, rac::edit::colour::kTrigger);
    CHECK(o.segments().size() == 12);
    for (const rac::edit::Segment& s : o.segments())
        CHECK(s.x0 >= 0 && s.x0 <= 200 && s.y0 >= 0 && s.y0 <= 100 && s.rgba == rac::edit::colour::kTrigger);
    // a sphere: three circles of 24; a path of 4 points: 3; the gizmo: 3 arrows of 3 strokes and a square of 4
    o.clear();
    o.sphere(ahead, 1.0f, 0xffffffffu);
    CHECK(o.segments().size() == 72);
    o.clear();
    o.path({{{10, 0, 0}}, {{10, 1, 0}}, {{11, 1, 0}}, {{11, 1, 1}}}, rac::edit::colour::kPath);
    CHECK(o.segments().size() == 3);
    o.clear();
    o.gizmo(ahead, 1.0f);
    CHECK(o.segments().size() == 13);
    // the view's rectangle within a larger picture (letterboxed): the centre moves with it
    const float rect2[4] = {20, 10, 160, 80};
    o.begin(m, rect2, 200, 100);
    CHECK(o.project(ahead, x, y) && std::fabs(x - 100) < 1e-3f && std::fabs(y - 50) < 1e-3f && o.segments().empty());
}

int main() {
    clock_tests();
    link_tests();
    client_tests();
    overlay_tests();
    std::printf(g_failed == 0 ? "edit: all passed\n" : "edit: %d failed\n", g_failed);
    return g_failed == 0 ? 0 : 1;
}
