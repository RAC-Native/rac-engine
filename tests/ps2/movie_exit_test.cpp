// The program ending while a movie is still being read (rac/ps2/movie_hw.cpp): its loader is stopped before what it uses goes. The disc
// is made up and slow; the sanitizers and the exit code are the check (run.sh, with FFmpeg's libavcodec as the games: without it there is no movie to open).
#include <rac/platform/platform.h>
#include <rac/ps2/movie_hw.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

namespace rac::platform {
void place_thread(ThreadKind) {}
}  // namespace rac::platform

namespace RAC_PS2_NS {
bool disc_open(const std::string&) { return true; }
bool disc_is_open() { return true; }
bool disc_read(uint32_t lba, uint32_t n, void* to) {  // a video packet in each sector, the first with a sequence header
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    for (uint32_t i = 0; i < n; ++i) {
        uint8_t* p = static_cast<uint8_t*>(to) + i * 2048;
        std::memset(p, 0x55, 2048);
        const uint8_t packet[] = {0, 0, 1, 0xe0, 2042 >> 8, 2042 & 255, 0x80, 0, 0}, header[] = {0, 0, 1, 0xb3, 0x20, 0x01, 0xc0, 0x14};
        std::memcpy(p, packet, sizeof packet);
        if (lba + i == 0) std::memcpy(p + sizeof packet, header, sizeof header);
    }
    return true;
}
}  // namespace RAC_PS2_NS

int main() {
    if (!RAC_PS2_NS::movie_hw_open(0, 64u << 20, 0)) return std::printf("movie at exit: FAILED (not opened)\n"), 1;
    std::printf("movie at exit: the program ends during the load (an error below is a failure)\n");
    std::fflush(stdout);
    return 0;
}
