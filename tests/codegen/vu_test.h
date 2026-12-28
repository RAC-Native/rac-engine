// tests/codegen/vu_test.h: what vu_programs.py's C++ is written against
#pragma once
#include <rac/ps2/vu_native.h>
#include <rac/ps2/vu_native_fast.h>

#include <cstddef>
#include <cstdint>

namespace RAC_PS2_NS {
struct VuProgram {
    VuNativeStep exact, fast, fast_vu0;
    const std::uint64_t* words;
    std::size_t count;
};
extern const VuProgram kVuPrograms[];
extern const std::size_t kVuProgramCount;
extern const bool kVuStops;  // compared along the way too, not at the end alone
}  // namespace RAC_PS2_NS
