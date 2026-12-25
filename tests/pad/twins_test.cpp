// Two pads of the same model (one GUID) and the first unplugged: the one left goes on vibrating (rac/pad/rumble.cpp, Linux's event
// devices, made up here: no device is opened).
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <rac/pad/dualsense.h>
#include <rac/pad/pad_lights.h>
#include <rac/pad/rumble.h>

static bool g_there[2] = {true, true};
static int g_uploads[2];
static std::chrono::steady_clock::duration g_later{};

namespace fake {
struct Clock : std::chrono::steady_clock {
    static time_point now() { return std::chrono::steady_clock::now() + g_later; }
};
static int open(const char* path, int) {
    int i = -1;
    if (std::sscanf(path, "/dev/input/event%d", &i) != 1 || i < 0 || i > 1 || !g_there[i]) return -1;
    return 100 + i;
}
static int close(int) { return 0; }
// (templates: a better match than the system's own, which the arguments' types bring in too)
template <typename T>
ssize_t write(int, const T*, size_t n) { return static_cast<ssize_t>(n); }
template <typename T>
int ioctl(int fd, unsigned long request, T arg) {
    void* p = nullptr;
    if constexpr (std::is_pointer_v<T>) p = arg;
    const int i = fd - 100;
    if (!g_there[i]) return errno = ENODEV, -1;
    if (request == EVIOCGID) {
        input_id id{};
        id.bustype = 3, id.vendor = 0x45e, id.product = 0x28e, id.version = 0x110;
        std::memcpy(p, &id, sizeof id);
    } else if (request == EVIOCSFF) {
        ++g_uploads[i];
        static_cast<ff_effect*>(p)->id = 0;
    } else if (_IOC_NR(request) == 0x20 + EV_FF) {
        static_cast<unsigned long*>(p)[FF_RUMBLE / (8 * sizeof(unsigned long))] |= 1ul << (FF_RUMBLE % (8 * sizeof(unsigned long)));
    }
    return 0;
}
}  // namespace fake
// (rumble.cpp itself, its calls to the system and its clock the ones above)
#define steady_clock steady_clock_of_the_test
namespace std::chrono { using steady_clock_of_the_test = fake::Clock; }
namespace rac::rumble { using fake::open; using fake::close; using fake::write; using fake::ioctl; }
#include "../../src/rac/pad/rumble.cpp"

static int g_bad = 0;
static void check(bool ok, const char* what) {
    std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
    g_bad += !ok;
}

int main() {
    using namespace rac::rumble;
    const std::string guid = "030000005e0400008e02000010010000";
    Output on, off;
    on.low = 1.0f;
    const auto frames = [&](auto&& frame) {
        g_uploads[0] = g_uploads[1] = 0;
        for (int k = 0; k < 20; ++k) frame(k % 2 != 0 ? on : off);
    };
    set(guid, on);
    check(g_uploads[0] == 1 && g_uploads[1] == 0, "one player: the first pad vibrates");
    g_there[0] = false;
    frames([&](const Output& o) { set(guid, o); });
    check(g_uploads[1] == 0, "the first one lost: not looked for at once");
    g_later += std::chrono::seconds(2);
    frames([&](const Output& o) { set(guid, o); });
    check(g_uploads[1] >= 18, "a second later the other one vibrates");
    g_there[1] = false;
    set(guid, off);
    g_later += std::chrono::seconds(2);
    set(guid, on);  // (none left: looked for once, no more)
    g_there[1] = true;
    g_later += std::chrono::seconds(2);
    frames([&](const Output& o) { set(guid, o); });
    check(g_uploads[1] == 0, "none found: not looked for each frame");
    shutdown();

    g_there[0] = g_there[1] = true;
    set_pads({{guid, 0, on}, {guid, 1, on}});
    g_there[0] = false;
    frames([&](const Output& o) { set_pads({{guid, 0, o}}); });  // (the second is now the first of its model)
    g_later += std::chrono::seconds(2);
    frames([&](const Output& o) { set_pads({{guid, 0, o}}); });
    check(g_uploads[1] >= 18, "two players, the first pad lost: the second's vibrates");
    shutdown();
    return g_bad != 0;
}
