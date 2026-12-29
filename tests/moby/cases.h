#pragma once
#include <rac/ps2/ee_interpreter.h>
#include <rac/ps2/ee_memory.h>

#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

// Use the same generated inputs with and without the EE program. Fingerprint
// only native outputs, including registers and the memory visible to callers.
// Pass fields individually for records that may contain padding.
class Fingerprint {
    uint64_t value_ = 0xcbf29ce484222325ull;

  public:
    void bytes(const void* data, size_t size) {
        auto p = static_cast<const unsigned char*>(data);
        while (size >= 8) {
            uint64_t word;
            std::memcpy(&word, p, 8);
            value_ = (value_ ^ word) * 0x100000001b3ull;
            value_ ^= value_ >> 29;
            p += 8;
            size -= 8;
        }
        for (size_t i = 0; i < size; ++i) value_ = (value_ ^ p[i]) * 0x100000001b3ull;
    }
    template <class... T> void add(const T&... fields) { (bytes(&fields, sizeof(fields)), ...); }
    uint64_t value() const { return value_; }
};

// One expected fingerprint per distinct layout in game order. With an
// image, keep the full comparison against the interpreter, case by case.
template <size_t N, class Run>
int run_cases(int argc, char** argv, const uint64_t (&expected)[N], Run run) {
    if (argc == 3) {
        const int game = std::atoi(argv[1]);
        if (game < 1 || game > 3) return 2;
        std::ifstream f(argv[2], std::ios::binary);
        std::vector<char> image((std::istreambuf_iterator<char>(f)), {});
        if (image.empty() || image.size() > 0x1800000 - 0x100000) return 2;
        std::memcpy(RAC_PS2_NS::ee_ram_ptr(0x100000), image.data(), image.size());
        RAC_PS2_NS::EeInterpreter ee;
        return run(ee, game, nullptr);
    }
    if (argc != 1) return 2;
    int bad = 0;
    for (size_t i = 0; i < N; ++i) {
        RAC_PS2_NS::EeInterpreter ee;
        Fingerprint hash;
        if (int rc = run(ee, int(i + 1), &hash)) return rc;
        std::printf("layout %zu: hash 0x%016" PRIx64 "\n", i + 1, hash.value());
        if (hash.value() != expected[i]) {
            std::printf("expected 0x%016" PRIx64 "\n", expected[i]);
            bad = 1;
        }
    }
    return bad;
}
