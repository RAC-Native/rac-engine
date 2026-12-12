// rac::edit with a stand-in game: the clock's frames, and the link's lines through a real socket on 127.0.0.1.
#include <rac/edit/edit_link.h>
#include <rac/edit/edit_overlay.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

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
    // the gizmo under the cursor: at (10, 0, 0), 2 long: y to the left (100 -> 90), z up (50 -> 40), x straight away from the
    // view (one pixel); the square between x and y seen edge on
    using rac::edit::GizmoPart;
    CHECK(rac::edit::gizmo_hit(o, ahead, 2.0f, 92, 51, 3) == GizmoPart::kY);
    CHECK(rac::edit::gizmo_hit(o, ahead, 2.0f, 101, 42, 3) == GizmoPart::kZ);
    CHECK(rac::edit::gizmo_hit(o, ahead, 2.0f, 80, 30, 3) == GizmoPart::kNone);
    CHECK(rac::edit::gizmo_hit(o, behind, 2.0f, 100, 50, 3) == GizmoPart::kNone);
    // the square seen from above it: the gizmo 4 below the view's axis
    const float below[3] = {10, 0, -4};
    float sx0 = 0, sy0 = 0;
    const float mid[3] = {below[0] + 1, below[1] + 1, below[2]};
    CHECK(o.project(mid, sx0, sy0) && rac::edit::gizmo_hit(o, below, 3.0f, sx0, sy0, 0.5f) == GizmoPart::kXY);
    // a drag: rays through two points of the z axis hold it there; along the axis, none; the plane under the ray
    const double at[3] = {10, 0, 0}, eye[3] = {0, 0, 0};
    const double up1[3] = {10 / std::sqrt(101.0), 0, 1 / std::sqrt(101.0)}, along[3] = {1, 0, 0}, off[3] = {10 / std::sqrt(126.0), 5 / std::sqrt(126.0), 1 / std::sqrt(126.0)};
    double q[3];
    CHECK(rac::edit::gizmo_point(GizmoPart::kZ, at, eye, up1, q) && std::fabs(q[2] - 1) < 1e-9 && q[0] == 10 && q[1] == 0);
    CHECK(rac::edit::gizmo_point(GizmoPart::kZ, at, eye, off, q) && q[0] == 10 && q[1] == 0 && std::fabs(q[2] - 10 * 1.0 * 10 / 125) < 1e-9);
    CHECK(!rac::edit::gizmo_point(GizmoPart::kX, at, eye, along, q));
    const double high[3] = {0, 0, 5}, down[3] = {0.6, 0, -0.8};
    CHECK(rac::edit::gizmo_point(GizmoPart::kXY, at, high, down, q) && std::fabs(q[0] - 3.75) < 1e-9 && q[1] == 0 && q[2] == 0);
    CHECK(!rac::edit::gizmo_point(GizmoPart::kXY, at, eye, up1, q) || q[2] == 0);
    CHECK(!rac::edit::gizmo_point(GizmoPart::kNone, at, eye, up1, q));
    // the view's rectangle within a larger picture (letterboxed): the centre moves with it
    const float rect2[4] = {20, 10, 160, 80};
    o.begin(m, rect2, 200, 100);
    CHECK(o.project(ahead, x, y) && std::fabs(x - 100) < 1e-3f && std::fabs(y - 50) < 1e-3f && o.segments().empty());
}

int main() {
    clock_tests();
    link_tests();
    overlay_tests();
    std::printf(g_failed == 0 ? "edit: all passed\n" : "edit: %d failed\n", g_failed);
    return g_failed == 0 ? 0 : 1;
}
