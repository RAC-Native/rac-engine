#include <rac/ps2/gs_snapshot.h>
#include <cassert>
#include <cstdio>

int main() {
    std::vector<uint8_t> pixels(1024);
    uint8_t* const address = pixels.data();
    std::vector<uint8_t> pending{2, 3};
    rac::ps2::GsSnapshot<std::vector<uint8_t>> menu(pixels, pending);
    unsigned mask = 0;
    auto change = [&](std::size_t at, std::size_t size) {
        assert(!(at % 256) && size == 256);
        mask |= 1u << (at / 256);
    };
    auto transfer = [&](auto& state) { pending.swap(state); };
    pixels[300] = 9;
    pending.push_back(4);
    assert(!menu.exchange(std::span(pixels).first(512), change, transfer));
    assert(!mask && pixels[300] == 9 && pending.size() == 3);
    assert(menu.exchange(pixels, change, transfer));
    assert(mask == 2 && !pixels[300] && pending.size() == 2);
    pixels[800] = 6;
    pending.clear();
    mask = 0;
    assert(menu.exchange(pixels, change, transfer));
    assert(mask == 10 && pixels[300] == 9 && !pixels[800] && pending.size() == 3);
    pixels[300] = 5;  // an intervening world frame
    assert(menu.exchange(pixels, change, transfer));
    assert(!pixels[300] && pixels[800] == 6 && pending.empty());
    assert(menu.exchange(pixels, change, transfer));
    assert(pixels.data() == address && pixels[300] == 5 && !pixels[800] && pending.size() == 3);
    std::puts("private GS memory: ok");
}
