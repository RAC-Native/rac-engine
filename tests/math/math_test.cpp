// tests/math: every function of rac::math, per game.
//   math_test <game>                                        the results' hash against the one recorded when the run below passed
//   math_test <game> <image> <address> [cases] [seed] [only]  each call also by the original routine in the image (the game's code and
//                                                           data), on the same memory: every buffer and the result compared
#include <rac/math/mem.h>
#include <rac/math/motion.h>
#include <rac/math/trig.h>
#include <rac/ps2/ee_interpreter.h>
#include <rac/ps2/ps2_fpu.h>

#include <cfenv>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return {}; }
uint32_t hw_read32(uint32_t) { return 0; }
void hw_write32(uint32_t, uint32_t) {}
}  // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;
namespace m = RAC_PS2_NS::math;
namespace fpu = RAC_PS2_NS::math::fpu;
using First = m::Trig<m::Programs::First>;
using Second = m::Trig<m::Programs::Second>;

namespace {

struct Random {
    uint64_t s;
    uint32_t next() {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        uint64_t x = s ^ (s >> 33);
        x *= 0xff51afd7ed558ccdull;
        return static_cast<uint32_t>(x >> 32);
    }
    uint32_t below(uint32_t n) { return static_cast<uint32_t>((static_cast<uint64_t>(next()) * n) >> 32); }
    float real(float a, float b) { return a + (b - a) * (static_cast<float>(next() >> 8) / 16777216.0f); }
    bool chance(uint32_t percent) { return below(100) < percent; }
};

// The buffers: D, A, B, C, E of 64 bytes each (a slot per matrix, pose or vector), then 1 KB for the copies.
constexpr uint32_t kSlots = 0x01e00000, kSlot = 0x40, kBytes = kSlots + 0x400, kEnd = kBytes + 0x400;
enum { D, A, B, C, E };

struct Call {
    int slot[5] = {D, A, B, C, E};  // where each name points (aliases)
    float f[5] = {};
    uint32_t i[4] = {};
    uint64_t q[2] = {};
    uint64_t result = 0;
    uint32_t at(int s) const { return kSlots + static_cast<uint32_t>(slot[s]) * kSlot; }
    template <class T = m::Vec4>
    T& ref(int s) const {
        return *reinterpret_cast<T*>(ee_ram_ptr(at(s)));
    }
    m::Mat4& mat(int s) const { return ref<m::Mat4>(s); }
    void ret(float v) { result = m::vu::bits(v); }
    void ret(int32_t v) { result = static_cast<uint32_t>(v); }
    void ret(uint32_t v) { result = v; }
};

// args: the registers a0 .. in order: - not read, D A B C E a buffer, i a number (the next of i[]), l a 64-bit one, m n o an address of the copies' KB
//       (i[0], i[1], i[2] as offsets); f12 .. take f[0 .. nf)
// in:   what A, B, C, E hold: v any vectors, u unit-size ones, a angles, q unit quaternions, r rotations, s colours, k a key, m distances and speeds, I whole numbers
// res:  0 none, i a word, f a float, l a doubleword
struct Case {
    const char* name;
    uint32_t at[4];
    const char* args;
    int nf;
    const char* in;
    char res;
    void (*run)(Call&, int game);
    const char* numbers = "";  // f[]: v any, a an angle, t 0 .. 1, u -1 .. 1, p positive; i[]: see numbers() below
};

#define M(expr) [](Call& c, [[maybe_unused]] int g) { expr; }
#define V(s) c.ref(s)
#define F(s) c.ref<float>(s)
#define SEED c.ref<uint32_t[16]>(E)[15]  // (the original's is the game's own: see seed_at)
// [](Call&) with Mo the game's Motion: RET a call with an answer, RUN one without
#define PER_GAME(stmt) [](Call& c, int g) { \
    const auto run = [&c]<int kGame>() { using Mo = m::Motion<kGame>; stmt; }; \
    if (g == 1) run.template operator()<1>(); else if (g == 2) run.template operator()<2>(); else if (g == 3) run.template operator()<3>(); else run.template operator()<4>(); }
#define RET(call) PER_GAME(c.ret(Mo::call))
#define RUN(call) PER_GAME(Mo::call)
#define TRIG(call) if (g < 3) First::call; else Second::call

uint32_t gp_of(int g) {
    constexpr uint32_t k[5] = {0, 0x166c00, 0x1aeff0, 0x1dc8b0, 0x22597f};
    return k[g];
}
uint32_t scale_at(int g) { return g == 1 ? gp_of(1) - 0x7e98 : g == 2 ? gp_of(2) - 0x76dc : gp_of(3) - 0x75a0; }
uint32_t step_at(int g) { return g == 2 ? gp_of(2) - 0x76c8 : g == 3 ? gp_of(3) - 0x758c : gp_of(4) - 0x7b7b; }

// the game's random seed: the original's in and out of the last word of E
uint32_t seed_at(int g) {
    constexpr uint32_t k[5] = {0, 0x12f4d8, 0x133be0, 0x1d4d80, 0x21dc80};
    return k[g];
}

const Case kCases[] = {
    {"timer_tick i32", {0x1fef68, 0x2e30e0, 0x40ba90, 0x55d148}, "D", 0, "t", 'i', M(c.ret(m::timer_tick(c.ref<int32_t>(D))))},
    {"timer_tick i16", {0x1fef98, 0x2e3110, 0x40bac0, 0x55d180}, "D", 0, "t", 'i', M(c.ret(m::timer_tick(c.ref<int16_t>(D))))},
    {"timer_tick u16", {0, 0, 0, 0x55d1b0}, "D", 0, "t", 'i', M(c.ret(m::timer_tick(c.ref<uint16_t>(D))))},
    {"timer_tick u8", {0x1fefc8, 0x2e3140, 0x40baf0, 0x55d1e0}, "D", 0, "t", 'i', M(c.ret(m::timer_tick(c.ref<uint8_t>(D))))},
    {"timer_tick u8, 2", {0, 0, 0, 0x55d210}, "D", 0, "t", 'i', M(c.ret(m::timer_tick(c.ref<uint8_t>(D))))},
    {"timer_tick_f", {0, 0x2e3170, 0x40bb20, 0x55d240}, "D", 0, "T", 'i', M(c.ret(m::timer_tick_f(c.ref<float>(D), ee_read<float>(step_at(g)))))},
    {"frame_scale_i", {0x1fef20, 0x2e3098, 0x40ba48, 0}, "i", 0, "", 'i', M(c.ret(m::frame_scale_i(static_cast<int32_t>(c.i[0]), ee_read<float>(scale_at(g))))), "s"},
    {"highest_bit_index", {0x1feff8, 0x2e31b0, 0, 0}, "i", 0, "", 'i', M(c.ret(m::highest_bit_index(static_cast<int32_t>(c.i[0])))), "w"},
    {"log2_rough", {0, 0, 0x40bb60, 0}, "", 1, "", 'f', M(c.ret(m::log2_rough(c.f[0]))), "p"},
    {"mem_fill32", {0x1ff040, 0x2e31f8, 0x40bba8, 0x55d2a8}, "mni", 0, "", 0, M(m::mem_fill32(kBytes + c.i[0], kBytes + c.i[1], static_cast<int32_t>(c.i[3]))), "4"},
    {"mem_clear128", {0x1ff068, 0x2e3220, 0x40bbd0, 0x55d2d0}, "mi", 0, "", 0, M(m::mem_clear128(kBytes + c.i[0], static_cast<int32_t>(c.i[3]))), "q"},
    {"mem_zero", {0, 0, 0x40bbf8, 0x55d2f8}, "mi", 0, "", 0, M(m::mem_zero(kBytes + c.i[0], static_cast<int32_t>(c.i[3]))), "2"},
    {"mem_copy", {0x1ff090, 0x2e3248, 0x40bcb8, 0x55d3b8}, "mni", 0, "", 0, M(m::mem_copy(kBytes + c.i[0], kBytes + c.i[1], static_cast<int32_t>(c.i[3]))), "1"},
    {"mem_copy128", {0x1ff128, 0x2e32e8, 0x40bd58, 0x55d470}, "mni", 0, "", 0, M(m::mem_copy128(kBytes + c.i[0], kBytes + c.i[1], static_cast<int32_t>(c.i[3]))), "q"},
    {"mem_copy128_down", {0, 0, 0x40bd80, 0x55d4a8}, "mni", 0, "", 0, M(m::mem_copy128_down(kBytes + c.i[0], kBytes + c.i[1], static_cast<int32_t>(c.i[3]))), "q"},
    {"mem_or128", {0x1ff150, 0x2e3310, 0x40bdb0, 0x55d4d8}, "mnoi", 0, "", 0, M(m::mem_or128(kBytes + c.i[0], kBytes + c.i[1], kBytes + c.i[2], static_cast<int32_t>(c.i[3]))), "q"},
    {"mem_equal64", {0, 0, 0, 0x55d508}, "mni", 0, "", 'i', M(c.ret(m::mem_equal64(kBytes + c.i[0], kBytes + c.i[1], static_cast<int32_t>(c.i[3])))), "e"},
    {"bytes_sum", {0x1ff7b8, 0x2e3a18, 0, 0x55d610}, "mi", 0, "", 'i', M(c.ret(m::bytes_sum(kBytes + c.i[0], static_cast<int32_t>(c.i[3])))), "1"},

    {"clip_outcode", {0x1ff1b0, 0x2e3378, 0, 0}, "A", 0, "v", 'i', M(c.ret(m::clip_outcode(V(A))))},
    {"sqrt_f", {0x1ff1e0, 0x2e33a8, 0, 0}, "", 1, "", 'f', M(c.ret(m::sqrt_f(c.f[0]))), "v"},
    {"abs", {0x1ff218, 0x2e33e0, 0, 0}, "", 1, "", 'f', M(c.ret(fpu::abs(c.f[0]))), "v"},
    {"max", {0x1ff220, 0x2e33e8, 0, 0}, "", 2, "", 'f', M(c.ret(fpu::max(c.f[0], c.f[1]))), "vv"},
    {"min", {0x1ff228, 0x2e33f0, 0, 0}, "", 2, "", 'f', M(c.ret(fpu::min(c.f[0], c.f[1]))), "vv"},
    {"clamp", {0x1ff240, 0x2e3408, 0, 0}, "", 3, "", 'f', M(c.ret(fpu::clamp(c.f[0], c.f[1], c.f[2]))), "vvv"},

    {"vec_clear", {0x1ff260, 0x2e3438, 0, 0}, "D", 0, "", 0, M(m::vec_clear(V(D)))},
    {"vec_set_unit_w", {0, 0x2e3440, 0, 0}, "D", 0, "", 0, M(m::vec_set_unit_w(V(D)))},
    {"vec_set_unit_z", {0x1ff268, 0x2e3448, 0, 0}, "D", 0, "", 0, M(m::vec_set_unit_z(V(D)))},
    {"vec_set_ones", {0, 0, 0x40be58, 0}, "D", 0, "", 0, M(m::vec_set_ones(V(D)))},
    {"vec4_abs", {0, 0x2e3418, 0x40be48, 0}, "DA", 0, "v", 0, M(m::vec4_abs(V(D), V(A)))},
    {"vec4_max", {0, 0, 0x40be18, 0}, "DAB", 0, "vv", 0, M(m::vec4_max(V(D), V(A), V(B)))},
    {"vec4_min", {0, 0, 0x40be30, 0}, "DAB", 0, "vv", 0, M(m::vec4_min(V(D), V(A), V(B)))},
    {"vec4_add", {0, 0x2e3458, 0, 0}, "DAB", 0, "vv", 0, M(m::vec4_add(V(D), V(A), V(B)))},
    {"vec4_mul", {0x1ff360, 0x2e3528, 0, 0}, "DAB", 0, "vv", 0, M(m::vec4_mul(V(D), V(A), V(B)))},
    {"vec4_scale", {0x1ff330, 0x2e3510, 0x40bec0, 0}, "DA", 1, "v", 0, M(m::vec4_scale(V(D), V(A), c.f[0])), "v"},
    {"vec3_add", {0x1ff278, 0x2e3470, 0, 0}, "DAB", 0, "vv", 0, M(m::vec3_add(V(D), V(A), V(B)))},
    {"vec3_add, 2", {0x1ff290, 0x2e3488, 0, 0}, "-AB", 0, "vv", 0, M(m::vec3_add(V(A), V(A), V(B)))},
    {"vec3_sub", {0x1ff2a8, 0x2e34a0, 0, 0}, "DAB", 0, "vv", 0, M(m::vec3_sub(V(D), V(A), V(B)))},
    {"vec3_sub, 2", {0x1ff2c0, 0, 0, 0}, "-AB", 0, "vv", 0, M(m::vec3_sub(V(A), V(A), V(B)))},
    {"vec3_mul", {0x1ff348, 0, 0, 0}, "DAB", 0, "vv", 0, M(m::vec3_mul(V(D), V(A), V(B)))},
    {"vec3_scale", {0x1ff300, 0x2e34e0, 0x40be90, 0}, "DA", 1, "v", 0, M(m::vec3_scale(V(D), V(A), c.f[0])), "v"},
    {"vec3_scale, 2", {0x1ff318, 0x2e34f8, 0x40bea8, 0}, "-A", 1, "v", 0, M(m::vec3_scale(V(A), V(A), c.f[0])), "v"},
    {"vec3_div", {0x1ff378, 0x2e3540, 0x40bed8, 0}, "DA", 1, "v", 0, M(m::vec3_div(V(D), V(A), c.f[0])), "v"},
    {"vec3_lerp", {0x1ff2d8, 0x2e34b8, 0x40be68, 0}, "DAB", 1, "vv", 0, M(TRIG(vec3_lerp(V(D), V(A), V(B), c.f[0]))), "t"},
    {"vec3_cross_ba", {0x1ff3c0, 0x2e3588, 0x40bf20, 0}, "DAB", 0, "vv", 0, M(m::vec3_cross_ba(V(D), V(A), V(B)))},
    {"vec3_dot", {0x1ff398, 0x2e3560, 0, 0}, "AB", 0, "vv", 'f', M(c.ret(m::vec3_dot(V(A), V(B))))},
    {"vec3_dot_fpu", {0, 0, 0x40bef8, 0}, "AB", 0, "vv", 'f', M(c.ret(m::vec3_dot_fpu(V(A), V(B))))},
    {"vec3_length", {0x1ff3d8, 0x2e35a0, 0x40bf38, 0}, "A", 0, "v", 'f', M(c.ret(m::vec3_length(V(A))))},
    {"vec2_length", {0x1ff408, 0x2e35d0, 0x40bf68, 0}, "A", 0, "v", 'f', M(c.ret(m::vec2_length(V(A))))},
    {"vec3_length2", {0x1ff430, 0x2e35f8, 0x40bf90, 0}, "A", 0, "v", 'f', M(c.ret(m::vec3_length2(V(A))))},
    {"vec3_distance", {0x1ff450, 0x2e3618, 0x40bfb0, 0}, "AB", 0, "vv", 'f', M(c.ret(m::vec3_distance(V(A), V(B))))},
    {"vec2_distance", {0x1ff488, 0x2e3650, 0x40bfe8, 0}, "AB", 0, "vv", 'f', M(c.ret(m::vec2_distance(V(A), V(B))))},
    {"vec3_distance2", {0, 0x2e3680, 0x40c018, 0}, "AB", 0, "vv", 'f', M(c.ret(m::vec3_distance2(V(A), V(B))))},
    {"vec2_distance2", {0, 0, 0x40c040, 0}, "AB", 0, "vv", 'f', M(c.ret(m::vec2_distance2(V(A), V(B))))},
    {"point_in_sphere", {0, 0x2e36a8, 0x40c060, 0}, "AB", 0, "uu", 'i', M(c.ret(m::point_in_sphere(V(A), V(B))))},
    {"spheres_overlap", {0x1ff4b8, 0x2e36f0, 0x40c0a8, 0x55d570}, "AB", 0, "uu", 'i', M(c.ret(m::spheres_overlap(V(A), V(B))))},
    {"in_front_of", {0, 0x2e4648, 0x40d088, 0x55d9c8}, "ABC", 0, "uuu", 'i', M(c.ret(m::in_front_of(V(A), V(B), V(C))))},
    {"vec3_set_length", {0x1ff500, 0x2e3738, 0x40c0f0, 0}, "DA", 1, "v", 0, M(m::vec3_set_length(V(D), V(A), c.f[0])), "v"},
    {"vec2_set_length", {0x1ff550, 0x2e3788, 0x40c140, 0}, "DA", 1, "v", 0, M(m::vec2_set_length(V(D), V(A), c.f[0])), "v"},
    {"vec3_clamp_length", {0x1ff598, 0x2e37d0, 0x40c188, 0}, "DA", 1, "u", 'i', M(c.ret(m::vec3_clamp_length(V(D), V(A), c.f[0]))), "p"},
    {"vec2_clamp_length", {0x1ff600, 0x2e3840, 0x40c1f8, 0}, "DA", 1, "u", 'i', M(c.ret(m::vec2_clamp_length(V(D), V(A), c.f[0]))), "p"},
    {"vec3_reflect", {0x1ff660, 0x2e38a8, 0x40c260, 0}, "DAB", 0, "vu", 0, M(m::vec3_reflect(V(D), V(A), V(B)))},

    {"rgba_to_vec", {0x1ff728, 0x2e3970, 0x40c328, 0x55d5b8}, "Di", 0, "", 0, M(m::rgba_to_vec(V(D), c.i[0])), "w"},
    {"vec_to_rgba", {0x1ff740, 0x2e3988, 0x40c340, 0x55d5d0}, "A", 0, "s", 'i', M(c.ret(m::vec_to_rgba(V(A))))},
    {"s16x4_to_vec4", {0, 0x2e39b0, 0x40c368, 0x55d5f8}, "Dl", 0, "", 0, M(m::s16x4_to_vec4(V(D), c.q[0]))},
    {"vec4_to_s16x4", {0x1ff768, 0x2e39c8, 0x40c380, 0}, "A", 1, "u", 'l', M(c.result = m::vec4_to_s16x4(V(A), c.f[0])), "v"},
    {"rgba_lerp", {0x200298, 0x2e4600, 0x40d020, 0x55d980}, "ii", 1, "", 'i', M(c.ret(m::rgba_lerp(c.i[0], c.i[1], c.f[0]))), "tww"},
    {"rgba_mul", {0, 0, 0x40d068, 0}, "ii", 0, "", 'i', M(c.ret(m::rgba_mul(c.i[0], c.i[1]))), "ww"},

    {"sin_vu", {0x1ff800, 0x2e3a60, 0x40c3e0, 0x55d658}, "", 1, "", 'f', M(c.ret(g < 3 ? First::sin_vu(c.f[0]) : Second::sin_vu(c.f[0]))), "a"},
    {"cos_vu", {0x1ff7e8, 0x2e3a48, 0x40c3c8, 0x55d640}, "", 1, "", 'f', M(c.ret(g < 3 ? First::cos_vu(c.f[0]) : Second::cos_vu(c.f[0]))), "a"},
    {"asin_f", {0x1ff818, 0x2e3a78, 0x40c3f8, 0x55d670}, "", 1, "", 'f', M(c.ret(m::asin_f(c.f[0]))), "u"},
    {"atan2_f", {0x1ff8b0, 0x2e3b10, 0x40c490, 0x55d708}, "", 2, "", 'f', M(c.ret(m::atan2_f(c.f[0], c.f[1]))), "vv"},
    {"angle_add", {0x2000e8, 0x2e4460, 0x40cec8, 0x55d828}, "", 2, "", 'f', M(c.ret(m::angle_add(c.f[0], c.f[1]))), "aa"},
    {"angle_sub", {0x200130, 0x2e44a8, 0x40cf10, 0x55d870}, "", 2, "", 'f', M(c.ret(m::angle_sub(c.f[0], c.f[1]))), "aa"},
    {"angle_wrap_turns", {0x200178, 0, 0, 0}, "", 1, "", 'f', M(c.ret(m::angle_wrap_turns(c.f[0]))), "a"},
    {"angle_wrap", {0, 0x2e44f0, 0x40cf58, 0x55d8b8}, "", 1, "", 'f', M(c.ret(m::angle_wrap(c.f[0]))), "v"},
    {"angle_dist", {0x2001f0, 0x2e4548, 0x40cfb0, 0x55d910}, "", 2, "", 'f', M(c.ret(m::angle_dist(c.f[0], c.f[1]))), "aa"},
    {"fraction", {0, 0x2e4580, 0, 0}, "", 1, "", 'f', M(c.ret(m::fraction(c.f[0]))), "v"},
    {"split_int_frac", {0x200228, 0x2e4590, 0, 0}, "D", 1, "", 'f', M(c.ret(m::split_int_frac(c.ref<float>(D), c.f[0]))), "v"},
    {"int_to_float", {0x200240, 0x2e45a8, 0, 0}, "i", 0, "", 'f', M(c.ret(fpu::from_int(static_cast<int32_t>(c.i[0])))), "w"},
    {"float_to_int", {0x200250, 0x2e45b8, 0, 0}, "", 1, "", 'i', M(c.ret(fpu::to_int(c.f[0]))), "v"},
    {"fmod_f", {0x200260, 0x2e45c8, 0x40cfe8, 0x55d948}, "", 2, "", 'f', M(c.ret(m::fmod_f(c.f[0], c.f[1]))), "vp"},

    {"mat3_identity", {0, 0x2e3c28, 0x40c5a8, 0}, "D", 0, "", 0, M(m::mat3_identity(c.mat(D)))},
    {"mat4_identity", {0x1ff9e8, 0x2e3c50, 0x40c5d0, 0}, "D", 0, "", 0, M(m::mat4_identity(c.mat(D)))},
    {"mat4_scaling", {0x1ffa18, 0x2e3c80, 0x40c600, 0}, "D", 1, "", 0, M(m::mat4_scaling(c.mat(D), c.f[0])), "v"},
    {"mat3_copy", {0x1ffcd8, 0x2e3f40, 0x40c8c0, 0}, "DA", 0, "v", 0, M(m::mat3_copy(c.mat(D), c.mat(A)))},
    {"mat3_copy_affine", {0x1ffcb8, 0x2e3f20, 0x40c8a0, 0}, "DA", 0, "v", 0, M(m::mat3_copy_affine(c.mat(D), c.mat(A)))},
    {"mat3_transpose", {0, 0x2e3fb0, 0x40c920, 0}, "DA", 0, "v", 0, M(TRIG(mat3_transpose(c.mat(D), c.mat(A))))},
    {"mat3_transpose_affine", {0x1ffcf8, 0x2e3f60, 0x40c8e0, 0}, "DA", 0, "v", 0, M(TRIG(mat3_transpose_affine(c.mat(D), c.mat(A))))},
    {"mat3_transform", {0x1ff6d0, 0x2e3918, 0x40c2d0, 0}, "DAB", 0, "vr", 0, M(m::mat3_transform(V(D), V(A), c.mat(B)))},
    {"mat4_transform", {0x1ff6f8, 0x2e3940, 0x40c2f8, 0}, "DAB", 0, "vv", 0, M(m::mat4_transform(V(D), V(A), c.mat(B)))},
    {"mat3_mul", {0x1ffd88, 0x2e4000, 0x40c960, 0}, "DAB", 0, "rv", 0, M(m::mat3_mul(c.mat(D), c.mat(A), c.mat(B)))},
    {"mat4_mul", {0x1ffdd8, 0x2e4050, 0x40c9b0, 0}, "DAB", 0, "rv", 0, M(m::mat4_mul(c.mat(D), c.mat(A), c.mat(B)))},
    {"mat4_add", {0x1ffe20, 0, 0, 0}, "DAB", 0, "vv", 0, M(m::mat4_add(c.mat(D), c.mat(A), c.mat(B)))},
    {"mat4_scale", {0x1ffd48, 0, 0, 0}, "DA", 1, "v", 0, M(m::mat4_scale(c.mat(D), c.mat(A), c.f[0])), "v"},
    {"euler_to_mat3", {0x1ffa50, 0x2e3cb8, 0x40c638, 0}, "DA", 0, "a", 0, M(TRIG(euler_to_mat3(c.mat(D), V(A))))},
    {"euler_to_mat4", {0x1ffa70, 0x2e3cd8, 0x40c658, 0}, "DA", 0, "a", 0, M(TRIG(euler_to_mat4(c.mat(D), V(A))))},
    {"euler_to_mat4_fpu", {0x1ffa90, 0x2e3cf8, 0x40c678, 0}, "DA", 0, "a", 0, M(m::euler_to_mat4_fpu(c.mat(D), V(A)))},

    {"quat_mul", {0x1ffe68, 0x2e4098, 0x40c9f8, 0}, "DAB", 0, "qq", 0, M(m::quat_mul(V(D), V(A), V(B)))},
    {"quat_mul_2", {0, 0, 0, 0x55d118}, "DAB", 0, "qq", 0, M(m::quat_mul_2(V(D), V(A), V(B)))},
    {"quat_nlerp", {0x1ffea8, 0x2e40d8, 0x40ca38, 0}, "DAB", 1, "qq", 0, M(m::quat_nlerp(V(D), V(A), V(B), c.f[0])), "t"},
    {"quat_from_axis_angle", {0x1fff28, 0x2e4160, 0x40cac0, 0}, "Di", 1, "", 0, M(TRIG(quat_from_axis_angle(V(D), static_cast<int32_t>(c.i[0]), c.f[0]))), "ax"},
    {"quat_to_mat3", {0x1fffe8, 0x2e4220, 0x40cb80, 0}, "AD", 0, "q", 0, M(TRIG(quat_to_mat3(c.mat(D), V(A))))},
    {"quat_to_mat4", {0x200060, 0x2e4298, 0x40cba0, 0}, "AD", 0, "q", 0, M(TRIG(quat_to_mat4(c.mat(D), V(A))))},
    {"quat_scale_to_mat4", {0, 0x2e4320, 0x40cd88, 0}, "ABCD", 0, "quv", 0, M(m::quat_scale_to_mat4(c.mat(D), V(A), V(B), V(C)))},
    {"quat_rotate", {0, 0, 0x40cbc0, 0}, "DAB", 0, "vq", 0, M(m::quat_rotate(V(D), V(A), V(B)))},
    {"quat_rotate3", {0, 0, 0x40cbf8, 0}, "DABCEF", 0, "uvvvq", 0, M(m::quat_rotate3(V(D), c.ref<m::Vec4[4]>(D)[1], c.ref<m::Vec4[4]>(D)[2], V(A), V(B), V(C), V(E)))},
    {"rotate_about", {0, 0, 0x40cca0, 0}, "DAB", 1, "vu", 0, M(Second::rotate_about(V(D), V(A), V(B), c.f[0])), "a"},
    // RAC1's and RAC2's overlay helpers (RAC1's in its ovl_24_25: 0x25cef0, 0x25d1d0, 0x25fb78, 0x25fc08)
    {"mat_to_quat", {0, 0x314a28, 0, 0}, "DA", 0, "r", 0, M(m::mat_to_quat(V(D), c.mat(A)))},
    {"quat_from_axis_sin", {0, 0x3167d8, 0, 0}, "DA", 1, "u", 0, M(m::quat_from_axis_sin(V(D), V(A), c.f[0])), "u"},
    {"quat_rotate_product", {0, 0x316748, 0, 0}, "DAB", 0, "vq", 0, M(m::quat_rotate_product(V(D), V(A), V(B)))},
    {"quat_axis_angle", {0, 0x314d18, 0, 0}, "DA", 1, "u", 0, M(TRIG(quat_axis_angle(V(D), V(A), c.f[0]))), "a"},
    {"vec_rotate_axis", {0, 0x316820, 0, 0}, "DAB", 1, "vu", 0, M(TRIG(vec_rotate_axis(V(D), V(A), V(B), c.f[0]))), "a"},
    {"pose_unpack", {0, 0x2e43b8, 0x40ce20, 0}, "AD", 0, "k", 0, M(m::pose_unpack(c.ref<m::Pose>(D), c.ref<uint64_t[3]>(A)))},
    {"pose_lerp", {0, 0x2e4410, 0x40ce78, 0}, "DAB", 1, "vv", 0, M(m::pose_lerp(c.ref<m::Pose>(D), c.ref<m::Pose>(A), c.ref<m::Pose>(B), c.f[0])), "t"},

    {"rand_mod", {0x257b50, 0x3104e8, 0x440848, 0x58ff08}, "i", 0, "", 'i', RET(rand_mod(SEED, static_cast<int32_t>(c.i[0]))), "N"},
    {"rand_range", {0x257b90, 0x310528, 0x440878, 0x58ff38}, "ii", 0, "", 'i', RET(rand_range(SEED, static_cast<int32_t>(c.i[0]), static_cast<int32_t>(c.i[1]))), "NM"},
    {"rand_range_f", {0x257be8, 0x310580, 0x4408c0, 0x58ff80}, "", 2, "", 'f', RET(rand_range_f(SEED, c.f[0], c.f[1])), "mp"},
    {"rand_range_signed_f", {0x257c48, 0x3105e0, 0x440918, 0x58ffd8}, "", 2, "", 'f', RET(rand_range_signed_f(SEED, c.f[0], c.f[1])), "mp"},
    {"rand_angle", {0x257cb0, 0x310648, 0x440978, 0x590038}, "", 0, "", 'f', RET(rand_angle(SEED))},
    {"rand_dir_scaled", {0x257d00, 0x310690, 0x440b30, 0}, "D", 2, "", 0, RUN(rand_dir_scaled(SEED, V(D), c.f[0], c.f[1])), "mp"},
    {"rand_sphere_point", {0x257d78, 0x310708, 0x440a88, 0}, "D", 2, "", 0, RUN(rand_sphere_point(SEED, V(D), c.f[0], c.f[1])), "mp"},
    {"vec_from_spherical", {0x262c50, 0x319278, 0x440cf8, 0}, "D", 3, "", 0, RUN(vec_from_spherical(V(D), c.f[0], c.f[1], c.f[2])), "paa"},
    {"quat_from_euler", {0x259f50, 0x312700, 0x443fd8, 0}, "DA", 0, "a", 0, RUN(quat_from_euler(V(D), V(A)))},
    {"cubic_interp", {0x257e20, 0x3107b0, 0x442098, 0x591cb8}, "", 5, "", 'f', M(c.ret(m::cubic_interp(c.f[0], c.f[1], c.f[2], c.f[3], c.f[4]))), "mmmvt"},
    {"vec3_cubic_interp", {0, 0x3107e8, 0x4420d0, 0}, "DABCE", 1, "mmmm", 0, M(m::vec3_cubic_interp(V(D), V(A), V(B), V(C), V(E), c.f[0])), "t"},
    {"cos_ease", {0x257e58, 0x310908, 0x4421e8, 0x591db0}, "", 3, "", 'f', RET(cos_ease(c.f[0], c.f[1], c.f[2])), "mmt"},
    {"angle_cos_ease", {0x257ef0, 0x3109a0, 0x442280, 0x591e60}, "", 3, "", 'f', RET(angle_cos_ease(c.f[0], c.f[1], c.f[2])), "aat"},
    {"vec3_cos_ease", {0x257f70, 0x310a20, 0x442300, 0}, "DAB", 1, "mm", 0, RUN(vec3_cos_ease(V(D), V(A), V(B), c.f[0])), "t"},
    {"angles_cos_ease", {0x258050, 0x310b00, 0x4423d8, 0x591f88}, "DAB", 1, "aa", 0, RUN(angles_cos_ease(V(D), V(A), V(B), c.f[0])), "t"},
    {"solve_quadratic", {0x2595a0, 0x3118f8, 0x443080, 0x592820}, "AB", 3, "mm", 'i', RET(solve_quadratic(F(A), F(B), c.f[0], c.f[1], c.f[2])), "mmm"},
    {"point_in_polygon", {0x259740, 0x311b48, 0x4432c0, 0x5929c0}, "ABi", 0, "mmmm", 'i', M(c.ret(m::point_in_polygon(V(A), &V(B), static_cast<int32_t>(c.i[0])))), "P"},
    {"closest_on_segment", {0x1fd1c8, 0x2e0278, 0x4059f8, 0x54e268}, "DABC", 0, "mmm", 'f', M(c.ret(m::closest_on_segment(V(D), V(A), V(B), V(C))))},
    {"lerp_f", {0x25b6a8, 0x313758, 0x444f60, 0x5949d8}, "", 3, "", 'f', M(c.ret(m::lerp_f(c.f[0], c.f[1], c.f[2]))), "vvt"},
    {"vec4_lerp", {0x25b6b8, 0x313768, 0x444f70, 0}, "DAB", 1, "vv", 0, M(m::vec4_lerp(V(D), V(A), V(B), c.f[0])), "t"},
    {"angle_lerp", {0x25b750, 0x313800, 0, 0x594a10}, "", 3, "", 'f', M(c.ret(m::angle_lerp(c.f[0], c.f[1], c.f[2]))), "aat"},
    {"spring_step", {0x25b798, 0x313848, 0x445010, 0x594a88}, "A", 4, "m", 0, RUN(spring_step(F(A), c.f[0], c.f[1], c.f[2], c.f[3])), "mggz"},
    {"approach_f", {0x25b868, 0x313998, 0x4450c0, 0x594ae8}, "A", 2, "m", 'f', M(c.ret(m::approach_f(F(A), c.f[0], c.f[1]))), "mz"},
    {"approach_i", {0, 0x3139f0, 0x445110, 0x594b18}, "Aii", 0, "I", 'f', M(c.ret(m::approach_i(c.ref<int32_t>(A), static_cast<int32_t>(c.i[0]), static_cast<int32_t>(c.i[1])))), "wP"},
    {"spring_to", {0x25b8c0, 0x313a58, 0x445168, 0x594d28}, "AB", 4, "mm", 'f', RET(spring_to(F(A), F(B), c.f[0], c.f[1], c.f[2], c.f[3])), "mggz"},
    {"spring_vec", {0, 0x313b08, 0x445208, 0x594dc8}, "ABC", 3, "mmm", 'f', RET(spring_vec(V(A), V(B), F(C), c.f[0], c.f[1], c.f[2])), "ggz"},
    {"seek_1d", {0x25b970, 0x313bf8, 0x445300, 0x594ff0}, "AB", 4, "mm", 'f', RET(seek_1d(F(A), F(B), c.f[0], c.f[1], c.f[2], c.f[3])), "mggz"},
    {"turn_diff", {0x25bb38, 0x313de8, 0x4454a8, 0x595188}, "i", 2, "", 'f', RET(turn_diff(static_cast<int32_t>(c.i[0]), c.f[0], c.f[1])), "daa"},
    {"turn_towards", {0x25bc00, 0x313eb0, 0x445558, 0x595238}, "Ai", 2, "a", 'f', RET(turn_towards(F(A), static_cast<int32_t>(c.i[0]), c.f[0], c.f[1])), "dag"},
    {"spring_angle", {0x25bc98, 0x313f48, 0x4455f0, 0x5952b8}, "ABi", 4, "am", 'f', RET(spring_angle(F(A), F(B), static_cast<int32_t>(c.i[0]), c.f[0], c.f[1], c.f[2], c.f[3])), "Daggz"},
    {"yaw_seek", {0x25be00, 0, 0, 0}, "AB", 4, "am", 'f', RET(yaw_seek(F(A), F(B), 0, c.f[0], c.f[1], c.f[2], c.f[3])), "aggz"},
    {"yaw_seek, 2", {0, 0x3140b0, 0x445758, 0x595420}, "ABi", 4, "am", 'f', RET(yaw_seek(F(A), F(B), static_cast<int32_t>(c.i[0]), c.f[0], c.f[1], c.f[2], c.f[3])), "Daggz"},
    {"angle_seek_rate", {0x258110, 0x310bc0, 0, 0}, "A", 5, "m", 'f', RET(angle_seek_rate(F(A), c.f[0], c.f[1], c.f[2], c.f[3], c.f[4])), "aaggz"},
    {"rgba_pack", {0x25bfe0, 0x314548, 0, 0}, "", 4, "", 'i', M(c.ret(m::rgba_pack(c.f[0], c.f[1], c.f[2], c.f[3]))), "tttt"},
    {"swap3_by_mask", {0x25c088, 0x3145f0, 0x445bf0, 0x595a60}, "ABCi", 0, "vvv", 0, M(m::swap3_by_mask(c.ref<uint32_t>(A), c.ref<uint32_t>(B), c.ref<uint32_t>(C), c.i[0])), "w"},
    {"color_swap_channels", {0x25c0e8, 0x314650, 0x445c50, 0x595ac0}, "ii", 0, "", 'i', M(c.ret(m::color_swap_channels(c.i[0], c.i[1]))), "ww"},
    {"mat3_normalize_columns", {0x25c170, 0x3146d8, 0x445cd8, 0}, "A", 0, "v", 0, M(m::mat3_normalize_columns(c.mat(A)))},
    {"local_offset_coord", {0x25c230, 0x314798, 0x445d88, 0}, "ABCi", 0, "vrv", 'f', M(c.ret(m::local_offset_coord(V(A), c.mat(B), V(C), static_cast<int32_t>(c.i[0])))), "x"},
    {"vec_damp_along", {0x25c2b0, 0x314818, 0x445df8, 0}, "DAB", 1, "vv", 0, M(m::vec_damp_along(V(D), V(A), V(B), c.f[0])), "t"},
};

float any_float(Random& r) {
    switch (r.below(12)) {
        case 0: return 0.0f;
        case 1: return -0.0f;
        case 2: return r.chance(50) ? 1.0f : -1.0f;
        case 3: return m::vu::flt((r.next() & 0x807fffffu) | ((1 + r.below(253)) << 23));  // any size
        case 4: return m::vu::flt((r.next() & 0x807fffffu) | ((100 + r.below(54)) << 23));
        case 5: return static_cast<float>(static_cast<int32_t>(r.below(201)) - 100);
        default: return r.real(-600.0f, 600.0f);
    }
}
// a distance, a speed: small, often 0
float motion(Random& r) { return r.chance(15) ? (r.chance(30) ? -0.0f : 0.0f) : r.chance(10) ? static_cast<float>(static_cast<int32_t>(r.below(5)) - 2) : r.chance(30) ? r.real(-0.05f, 0.05f) : r.real(-4.0f, 4.0f); }
float angle(Random& r) {
    switch (r.below(10)) {
        case 0: return 0.0f;
        case 1: return r.chance(50) ? m::kPi : -m::kPi;
        case 2: return r.chance(50) ? m::kHalfPi : -m::kHalfPi;
        case 3: return r.real(-0.001f, 0.001f);
        case 4: return r.real(-9.0f, 9.0f);
        default: return r.real(-3.1415f, 3.1415f);
    }
}
m::Vec4 quaternion(Random& r) {
    if (r.chance(8)) return m::Vec4{0.0f, 0.0f, 0.0f, r.chance(50) ? 1.0f : -1.0f};
    m::Vec4 q{r.real(-1.0f, 1.0f), r.real(-1.0f, 1.0f), r.real(-1.0f, 1.0f), r.real(-1.0f, 1.0f)};
    const float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w) + 0.0001f;
    return m::Vec4{q.x / l, q.y / l, q.z / l, q.w / l};
}

void fill(Random& r, char kind, int slot) {
    auto& v = *reinterpret_cast<m::Vec4(*)[4]>(ee_ram_ptr(kSlots + static_cast<uint32_t>(slot) * kSlot));
    const bool same = r.chance(5);
    for (int i = 0; i < 4; ++i) {
        float* f = &v[i].x;
        if (kind == 'q') {
            v[i] = quaternion(r);
            continue;
        }
        for (int k = 0; k < 4; ++k) {
            switch (kind) {
                case 'u': case 'r': f[k] = r.chance(10) ? 0.0f : r.real(-1.0f, 1.0f); break;
                case 'a': f[k] = angle(r); break;
                case 'm': f[k] = motion(r); break;
                case 'I': f[k] = m::vu::flt(r.chance(80) ? r.below(400) - 200 : r.next()); break;
                case 's': f[k] = r.chance(10) ? r.real(-300.0f, 600.0f) : r.real(0.0f, 255.0f); break;
                case 'k': f[k] = m::vu::flt(r.next()); break;
                default: f[k] = same ? 3.0f : any_float(r); break;
            }
        }
    }
}

void make(Random& r, const Case& k, Call& c, int g) {
    for (uint32_t a = kSlots; a < kEnd; a += 4) ee_write<uint32_t>(a, r.next());
    if (k.in[0] == 't') ee_write<uint32_t>(c.at(D), r.chance(60) ? r.below(4) << (r.chance(20) ? 14 : 0) : r.next());
    else if (k.in[0] == 'T') {
        ee_write<float>(step_at(g), r.chance(50) ? 1.0f / 60.0f : r.real(0.01f, 0.1f));
        ee_write<float>(c.at(D), r.chance(20) ? 0.0f : r.chance(20) ? ee_read<float>(step_at(g)) : r.real(-0.02f, 0.2f));
    } else for (int s = 0; k.in[s] != 0; ++s) fill(r, k.in[s], std::strcmp(k.name, "quat_rotate3") == 0 ? s : s + 1);
    if (k.args[0] == 'D' && k.args[1] == 'A' && k.args[2] != 'i' && r.chance(30)) {  // the result over an operand
        c.slot[D] = k.args[2] == 'B' && r.chance(50) ? B : A;
        if (r.chance(10) && k.args[2] == 'B') c.slot[B] = c.slot[A];
        if (c.slot[B] == c.slot[A]) c.slot[D] = A;
    }
    c.q[0] = (static_cast<uint64_t>(r.next()) << 32) | r.next();
    int nf = 0, ni = 0;
    for (const char* p = k.numbers; *p != 0; ++p) switch (*p) {
            case 'v': c.f[nf++] = any_float(r); break;
            case 'a': c.f[nf++] = angle(r); break;
            case 'm': c.f[nf++] = motion(r); break;
            case 'g': c.f[nf++] = r.chance(5) ? 0.0f : r.chance(50) ? r.real(0.0f, 0.1f) : r.real(0.0f, 1.0f); break;
            case 'z': c.f[nf++] = r.chance(15) ? 0.0f : r.chance(50) ? r.real(0.0f, 0.2f) : r.real(0.0f, 6.0f); break;
            case 'N': c.i[ni++] = r.chance(80) ? 1 + r.below(200) : (r.next() | 1u); break;
            case 'M': c.i[ni++] = c.i[0] + r.below(300); break;
            case 'P': c.i[ni++] = 3 + r.below(6); break;
            case 'd': c.i[ni++] = r.below(3) - 1; break;
            case 'D': c.i[ni++] = r.below(4) - 1; break;
            case 't': c.f[nf++] = r.chance(20) ? static_cast<float>(r.below(2)) : r.real(0.0f, 1.0f); break;
            case 'u': c.f[nf++] = r.chance(10) ? (r.chance(50) ? 1.0f : -1.0f) : r.real(-1.0f, 1.0f); break;
            case 'p': c.f[nf++] = r.chance(50) ? r.real(0.001f, 3.0f) : r.real(0.1f, 3000.0f); break;
            case 'w': c.i[ni++] = r.chance(20) ? r.below(9) : r.next() >> r.below(32); break;
            case 'x': c.i[ni++] = r.below(3); break;
            case 's':
                c.i[ni++] = r.below(2001) - 1000;
                ee_write<float>(scale_at(g), r.chance(50) ? 1.0f : r.real(0.5f, 2.5f));
                break;
            default: {  // the copies: three places in the KB apart from one another, and a length
                const uint32_t unit = *p == 'q' ? 16 : *p == 'e' ? 8 : *p == '4' ? 4 : *p == '2' ? 2 : r.chance(40) ? 16 : r.chance(50) ? 4 : 1;
                for (uint32_t i = 0; i < 3; ++i) c.i[i] = i * 0x150 + r.below(0x40 / unit) * unit;
                c.i[3] = (1 + r.below(0x100 / unit)) * unit + (*p == '2' ? 16 : 0);  // (RAC3's mem_zero runs away under 14 bytes)
                if (*p == '4' || (*p == 'q' && g != 4)) c.i[3] -= r.below(unit);  // (Deadlocked's count on whole quads)
                if (*p == '1' && k.args[1] == 'n') c.i[1] = r.chance(80) ? (c.i[1] & ~15u) | (c.i[0] & 15u) : c.i[1];
                if (*p == 'e' && r.chance(60)) {
                    for (uint32_t i = 0; i < c.i[3]; i += 8) ee_write<uint64_t>(kBytes + c.i[1] + i, ee_read<uint64_t>(kBytes + c.i[0] + i));
                    if (r.chance(30)) ee_write<uint8_t>(kBytes + c.i[1] + r.below(c.i[3]), 1);
                }
            }
        }
}

// recorded when the functions and the originals agreed on 20,000 cases each
constexpr uint64_t kExpected[5] = {0, 0x4e752f3c7ceea0c2, 0x9abf9e7dc9eb6868, 0xe9eb59831195249c, 0xe697ec42a0af4f93};

uint64_t mix(uint64_t h, const void* p, size_t n) {
    const auto* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

}  // namespace

int main(int argc, char** argv) {
    const int g = argc > 1 ? std::atoi(argv[1]) : 0;
    if (g < 1 || g > 4) return 2;
    const bool original = argc > 3;
    const int cases = argc > 4 ? std::atoi(argv[4]) : 200;
    const uint64_t seed = argc > 5 ? std::strtoull(argv[5], nullptr, 0) : 1;
    init_memory();
    ps2fpu::enter_ee_rounding();  // (as the games run this code)
    EeInterpreter ee;
    if (original) {
        std::ifstream f(argv[2], std::ios::binary);
        std::vector<char> b((std::istreambuf_iterator<char>(f)), {});
        const uint32_t to = static_cast<uint32_t>(std::strtoul(argv[3], nullptr, 16));
        if (b.empty() || to + b.size() > kSlots) return std::fprintf(stderr, "no image\n"), 2;
        std::memcpy(ee_ram_ptr(to), b.data(), b.size());
        // the VU0 programs: the MPG code before them and how many words there are, sent as the game does
        constexpr uint32_t kMpg[5][2] = {{}, {0x10e4cc, 94}, {0x10e9ec, 94}, {0x10f1ac, 96}, {0x10f1ec, 148}};
        const uint32_t n = kMpg[g][1], chain = kEnd + 0x100;
        ee_write<uint64_t>(chain, (7ull << 28) | ((n * 8 + 8 + 15) / 16));
        ee_write<uint64_t>(chain + 8, 0);
        ee_write<uint32_t>(chain + 16, 0);
        ee_write<uint32_t>(chain + 20, ee_read<uint32_t>(kMpg[g][0]));
        for (uint32_t i = 0; i < n * 2; ++i) ee_write<uint32_t>(chain + 24 + i * 4, ee_read<uint32_t>(kMpg[g][0] + 4 + i * 4));
        for (uint32_t i = 0; i < 2; ++i) ee_write<uint32_t>(chain + 24 + (n * 2 + i) * 4, 0);
        ee_vif0_chain(chain, false);
    }
    uint64_t hash = 0xcbf29ce484222325ull;
    int functions = 0, wrong = 0;
    std::vector<uint8_t> before(kEnd - kSlots), mine(before.size()), theirs(before.size());
    for (const Case& k : kCases) {
        if (k.at[g - 1] == 0 || (argc > 6 && std::strcmp(argv[6], k.name) != 0)) continue;
        ++functions;
        Random r{seed * 1000003 + k.at[g - 1]};
        int bad = 0;
        const bool bound = original && g == 1 && std::strcmp(k.name, "spring_step") == 0;
        for (int n = 0; n < cases; ++n) {
            Call c;
            make(r, k, c, g);
            std::memcpy(before.data(), ee_ram_ptr(kSlots), before.size());
            if (bound) c.ret(m::Motion<1>::spring_step_bound(c.ref<float>(A), c.f[0], c.f[1], c.f[2], c.f[3]));
            else k.run(c, g);
            std::memcpy(mine.data(), ee_ram_ptr(kSlots), mine.size());
            hash = mix(mix(hash, mine.data(), mine.size()), &c.result, 8);
            if (!original) continue;
            std::memcpy(ee_ram_ptr(kSlots), before.data(), before.size());
            EeCpu& cpu = ee.cpu();
            int reg = 4, next_i = 0;
            for (const char* a = k.args; *a != 0; ++a, ++reg) {
                uint32_t v = 0;
                if (*a >= 'A' && *a <= 'E') v = c.at(std::strchr("DABCE", *a) - "DABCE");
                else if (*a >= 'm' && *a <= 'o') v = kBytes + c.i[*a - 'm'];
                else if (*a == 'i') v = std::strchr(k.args, 'm') != nullptr ? c.i[3] : c.i[next_i++];
                cpu.set32(reg, static_cast<int32_t>(v));
                if (*a == 'l') cpu.gpr[reg].lo = c.q[0];
            }
            if (std::strcmp(k.name, "quat_rotate3") == 0) {
                const uint32_t regs[7] = {c.at(D), c.at(D) + 16, c.at(D) + 32, c.at(A), c.at(B), c.at(C), c.at(E)};
                for (int i = 0; i < 7; ++i) cpu.set32(4 + i, static_cast<int32_t>(regs[i]));
            }
            for (int i = 0; i < k.nf; ++i) cpu.fpr[12 + i] = c.f[i];
            constexpr uint32_t kSeed = kSlots + 4 * kSlot + 60;
            ee_write<uint32_t>(seed_at(g), ee_read<uint32_t>(kSeed));
            const bool ran = ee.call(k.at[g - 1], {}, gp_of(g));
            ee_write<uint32_t>(kSeed, ee_read<uint32_t>(seed_at(g)));
            if (!ran) {
                std::printf("%s: the original stopped: %s\n", k.name, ee.error().c_str());
                ++bad;
                break;
            }
            std::memcpy(theirs.data(), ee_ram_ptr(kSlots), theirs.size());
            uint64_t ret = 0;
            if (k.res == 'i') ret = cpu.r32(2);
            else if (k.res == 'l') ret = cpu.gpr[2].lo;
            else if (k.res == 'f' || bound) ret = m::vu::bits(cpu.fpr[0]);
            if (std::strcmp(k.name, "vec3_cross_ba") == 0) std::memcpy(&theirs[c.at(D) - kSlots + 12], &mine[c.at(D) - kSlots + 12], 4);  // (the register's)
            if (ret == c.result && mine == theirs) continue;
            if (++bad > 2) continue;
            std::printf("%s case %d (D in %d): result %016" PRIx64 ", the original's %016" PRIx64 "; f %08x %08x %08x i %x %x %x %x\n", k.name, n, c.slot[D], c.result, ret,
                        m::vu::bits(c.f[0]), m::vu::bits(c.f[1]), m::vu::bits(c.f[2]), c.i[0], c.i[1], c.i[2], c.i[3]);
            int shown = 0;
            for (size_t i = 0; i < mine.size() && shown < 6; i += 4)
                if (std::memcmp(&mine[i], &theirs[i], 4) != 0) {
                    uint32_t w[3];
                    std::memcpy(&w[0], &before[i], 4), std::memcpy(&w[1], &mine[i], 4), std::memcpy(&w[2], &theirs[i], 4);
                    std::printf("   +%03zx was %08x: %08x, the original's %08x\n", i, w[0], w[1], w[2]), ++shown;
                }
            for (int s = 1; s < 4; ++s) {
                uint32_t w[4];
                std::memcpy(w, &before[static_cast<size_t>(s) * kSlot], 16);
                std::printf("   %c %08x %08x %08x %08x\n", "DABCE"[s], w[0], w[1], w[2], w[3]);
            }
        }
        if (bad != 0) std::printf("%s: %d of %d cases differ\n", k.name, bad, cases), ++wrong;
    }
    std::printf("game %d: %d functions, hash 0x%016" PRIx64 "\n", g, functions, hash);
    if (original) {
        std::printf("game %d: %d of %d functions differ from the original's, %d cases each\n", g, wrong, functions, cases);
        return wrong == 0 ? 0 : 1;
    }
    if (hash != kExpected[g]) return std::printf("game %d: the hash was 0x%016" PRIx64 "\n", g, kExpected[g]), 1;
    return 0;
}
