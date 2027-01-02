// rac/anim/pose.cpp: see pose.h. The original works on the scratchpad, 0x40 bytes a joint, with lists through them; here the joints are
// the host's, and what is kept is the arithmetic: every operation, in its order.
//
// The VU clamps every operand and result. In the EE's float mode (toward zero, no denormals) an operation on numbers gives a number, so
// clamping what is read from memory is enough: load() and key() do, and the rest are plain vector operations.
#include <rac/anim/pose.h>

#include <algorithm>
#include <bit>
#include <cstring>

namespace RAC_PS2_NS::anim {
namespace {

using math::Mat4;
using math::Vec4;
typedef float V4 __attribute__((vector_size(16)));
typedef uint32_t U4 __attribute__((vector_size(16)));

constexpr V4 kOne3{1.0f, 1.0f, 1.0f, 0.0f};
constexpr float kS15 = 1.0f / 32768.0f;

inline V4 clamped(U4 u) {
    const U4 inf{0x7f800000u, 0x7f800000u, 0x7f800000u, 0x7f800000u};
    const U4 big = (U4)((u & inf) == inf);
    u = (u & ~big) | (((u & 0x80000000u) | 0x7f7fffffu) & big);
    return std::bit_cast<V4>(u);
}
inline U4 load_raw(uint32_t at) {
    U4 u;
    std::memcpy(&u, ee_ram_ptr_read(at & ~15u), sizeof u);
    return u;
}
inline V4 load(uint32_t at) { return clamped(load_raw(at)); }
inline void store(Vec4& d, V4 v) { std::memcpy(&d, &v, sizeof v); }

// a key's four halfwords, times `unit`
inline V4 key(uint64_t k, float unit) {
    if constexpr (std::endian::native == std::endian::little) {
        typedef int16_t S4 __attribute__((vector_size(8)));
        return __builtin_convertvector(std::bit_cast<S4>(k), V4) * unit;
    } else {
        const auto h = [k](int i) { return static_cast<float>(static_cast<int16_t>(k >> (16 * i))); };
        return V4{h(0), h(1), h(2), h(3)} * unit;
    }
}

struct Joint {
    V4 rotation, scale, move;
    uint32_t parent;
    bool scaled;
};
struct Rows {
    V4 r[4];
};

// A joint's number from its place in the scratchpad; past every joint for a place elsewhere. An override whose joint is not set yet
// names address 0: the original writes there and the pose stays as it is.
inline uint32_t index(uint32_t place) { return (place >> 14) == (0x70000000u >> 14) ? (place >> 6) & 0xffu : ~0u; }

inline V4 xyz(V4 v, V4 w) { return V4{v[0], v[1], v[2], w[3]}; }
inline float sum(V4 v) { return ((v[0] + v[1]) + v[2]) + v[3]; }
inline bool negative(float v) { return math::vu::neg(v); }

// a and b, weighted already, along the shorter arc and back to length 1
inline V4 blend(V4 a, V4 b) {
    const V4 q = negative(sum(a * b)) ? a - b : a + b;
    return q * math::vu::qrsqrt(1.0f, sum(q * q));
}

inline V4 rotate(const Rows& m, V4 v) { return (m.r[0] * v[0] + m.r[1] * v[1]) + m.r[2] * v[2]; }
inline V4 transform(const Rows& m, V4 v) { return rotate(m, v) + m.r[3]; }

// the rows of a rotation scaled, and of a move
inline Rows matrix(const Joint& j) {
    const V4 q = j.rotation, q2 = q + q, w = q2 * q[3], x = q2 * q[0], y = q2 * q[1];
    const float zz = q2[2] * q[2];
    Rows m;
    m.r[0] = V4{(1.0f - y[1]) - zz, x[1] - w[2], x[2] + w[1], 0.0f};
    m.r[1] = V4{(0.0f + w[2]) + x[1], (1.0f - x[0]) - zz, y[2] - w[0], 0.0f};
    m.r[2] = V4{(0.0f - w[1]) + x[2], (0.0f + w[0]) + y[2], (1.0f - x[0]) - y[1], 0.0f};
    if (j.scaled)
        for (int i = 0; i < 3; ++i) m.r[i] = xyz(m.r[i] * j.scale[i], m.r[i]);
    m.r[3] = V4{0.0f + j.move[0], 0.0f + j.move[1], 0.0f + j.move[2], 1.0f};
    return m;
}

// a set of joints, in the order they were added
struct Set {
    uint8_t member[256];
    int32_t n = 0;
    bool in[256] = {};
    void add(uint32_t j) {
        if (in[j]) return;
        in[j] = true, member[n++] = static_cast<uint8_t>(j);
    }
};

// The joints with a scale of their own, linked as the original links them. The second keyframe adds each of its joints at the end even when
// it is in the list already (the original looks for the mark in the wrong word), which drops those that followed it: nothing when both
// name the same joints in one order, and a joint lost goes unscaled in the game too.
struct Chain {
    int16_t next[256], head = -1, tail = -1;
    void add(uint32_t j) {
        (tail < 0 ? head : next[tail]) = static_cast<int16_t>(j);
        tail = static_cast<int16_t>(j), next[j] = -1;
    }
    template <class Each>
    void each(const Each& f) const {
        for (int j = head; j >= 0; j = next[j]) f(static_cast<uint32_t>(j));
    }
};

// The live solver and the snapshot solver differ only in where the job's
// offsets point. Specialize at compile time so neither consults the other.
template<bool Local>
struct Pose {
    const uint8_t* bytes;
    explicit Pose(const uint8_t* base) : bytes(base) {}
    template<class T> T read(uint32_t offset) const {
        if constexpr (!Local) return ee_read<T>(offset);
        T v;
        std::memcpy(&v, bytes + offset, sizeof v);
        return v;
    }
    U4 raw(uint32_t offset) const {
        if constexpr (!Local) return load_raw(offset);
        return read<U4>(offset & ~15u);
    }
    V4 load(uint32_t offset) const { return clamped(raw(offset)); }

    Joint joint[256];      // (kMaxJoints of them; the rest so that no key's joint falls outside)
    V4 own[2][256];        // the scales that the joint's children do not take, per keyframe
    V4 other[256];         // the second keyframe's scales or moves, while they are blended
    Chain owns;
    bool named[256] = {};  // (in owns, by the first keyframe)
    float t = 0.0f, rest = 1.0f;

    V4 lerp(V4 a, V4 b) const { return a * rest + b * t; }

    template <class Scale, class Own, class Move>
    void read_key(uint32_t job, int k, const Scale& scale, const Own& own, const Move& move) {
        const uint32_t d = job + job::kKey + 0x10u * static_cast<uint32_t>(k), at = read<uint32_t>(d + job::kKeyAt);
        uint32_t p = at + read<uint16_t>(d + job::kKeyScales);
        const uint32_t moves = at + read<uint16_t>(d + job::kKeyMoves);
        for (; p != moves; p += 8) {
            const auto h = [this, p](uint32_t i) { return static_cast<float>(read<uint16_t>(p + i)); };
            const V4 v = V4{h(0), h(2), h(4), 0.0f} * (1.0f / 4096.0f);
            const uint32_t w = read<uint16_t>(p + 6);
            if ((w & 0x8000u) != 0) scale(w & 0xffu, v);
            else own(w & 0xffu, v);
        }
        for (int32_t n = read<int16_t>(d + job::kKeyMoveCount); n != 0; --n, p += 8) {
            const uint64_t v = read<uint64_t>(p);
            move(static_cast<uint32_t>(v >> 48) & 0xffu, key(v, 1.0f));
        }
    }

    // the first keyframe alone
    void one_key(uint32_t job, int32_t count) {
        read_key(job, 0, [&](uint32_t j, V4 v) { joint[j].scale = v, joint[j].scaled = true; },
                 [&](uint32_t j, V4 v) { owns.add(j), own[0][j] = v; }, [&](uint32_t j, V4 v) { joint[j].move = v; });
        uint32_t at = read<uint32_t>(job + job::kKey);
        for (int32_t j = 0; j < count; ++j, at += 8) joint[j].rotation = key(read<uint64_t>(at), kS15);
    }

    // between the two; what neither keyframe names stays as it was, to the bit
    void two_keys(uint32_t job, int32_t count, uint32_t work) {
        // A shorter skeleton can use keys from a longer one. Only the first
        // count joints have rest data. Keep the order of the own-scale chain
        // (including links past count), but never blend uninitialised joints.
        const auto limit = static_cast<uint32_t>(count);
        Set scaled, moved;
        read_key(job, 0, [&](uint32_t j, V4 v) { scaled.add(j), joint[j].scale = v, other[j] = kOne3; },
                 [&](uint32_t j, V4 v) { owns.add(j), named[j] = true, own[0][j] = v, own[1][j] = kOne3; }, [](uint32_t, V4) {});
        read_key(job, 1, [&](uint32_t j, V4 v) { scaled.add(j), other[j] = v; },
                 [&](uint32_t j, V4 v) {
                     if (!named[j]) own[0][j] = kOne3;
                     // The first count records had their +0x1c cleared.
                     // Beyond them a stale link can keep this key from
                     // re-appending an entry and cutting off its successors.
                     if (j < limit || !work || read<uint32_t>(work + 0x10 + j * 0x20 + 0x1c) == 0) owns.add(j);
                     own[1][j] = v;
                 },
                 [](uint32_t, V4) {});
        for (int32_t i = 0; i < scaled.n; ++i) {
            if (scaled.member[i] >= limit) continue;
            Joint& j = joint[scaled.member[i]];
            j.scale = lerp(j.scale, other[scaled.member[i]]), j.scaled = true;
        }
        owns.each([&](uint32_t j) { own[0][j] = lerp(own[0][j], own[1][j]); });

        const auto skip = [](uint32_t, V4) {};
        read_key(job, 0, skip, skip, [&](uint32_t j, V4 v) {
            if (j < limit) moved.add(j), other[j] = joint[j].move, joint[j].move = v;
        });
        read_key(job, 1, skip, skip, [&](uint32_t j, V4 v) { if (j < limit) moved.add(j), other[j] = v; });
        for (int32_t i = 0; i < moved.n; ++i) joint[moved.member[i]].move = lerp(joint[moved.member[i]].move, other[moved.member[i]]);

        const bool plain = (read<int16_t>(job + job::kFlags) & 0x400) != 0;
        uint32_t a = read<uint32_t>(job + job::kKey), b = read<uint32_t>(job + job::kKey + 0x10);
        for (int32_t j = 0; j < count; ++j, a += 8, b += 8) {
            const V4 p = key(read<uint64_t>(a), kS15), q = key(read<uint64_t>(b), kS15);
            if (plain) {
                joint[j].rotation = lerp(p, q);
                continue;
            }
            const V4 v = lerp(p, negative(sum(p * q)) ? q * -1.0f : q);
            joint[j].rotation = v * math::vu::qrsqrt(1.0f, sum(v * v));
        }
    }

    // a channel: another animation's joints, some of them, over these by its weight
    void channel(uint32_t c, uint32_t count) {
        const float w = math::vu::clamp(read<float>(c + 8)), keep = 1.0f - w;
        uint32_t r = read<uint32_t>(c + 0x10);
        for (int32_t n = read<uint16_t>(c + 2); n > 0; --n, r += 0x30) {
            const uint32_t id = index(read<uint32_t>(r + 0x2c));
            if (id >= count) continue;
            Joint& j = joint[id];
            j.rotation = blend(j.rotation * keep, load(r) * w);
            j.scale = j.scale * keep + load(r + 0x10) * w;
            j.move = j.move * keep + load(r + 0x20) * w;
            j.scaled = j.scaled || read<uint32_t>(r + 0x1c) != 0;
        }
    }

    // a layer: one joint turned, scaled and moved further, or (its kind not 0) brought to the layer's by its weight
    void layer(uint32_t l, uint32_t count) {
        const uint32_t id = index(read<uint32_t>(l + 4));
        if (id >= count) return;
        Joint& j = joint[id];
        const V4 q = load(l + 0x10), s = load(l + 0x20), m = load(l + 0x30), p = j.rotation;
        if (read<uint8_t>(l + 3) == 0) {
            const V4 cross = V4{p[1], p[2], p[0], 0.0f} * V4{q[2], q[0], q[1], 0.0f} - V4{q[1], q[2], q[0], 0.0f} * V4{p[2], p[0], p[1], 0.0f};
            const V4 dot = q * p, v = (q * p[3] + p * q[3]) + cross;
            j.rotation = V4{v[0], v[1], v[2], dot[3] - ((dot[0] + dot[1]) + dot[2])};
            j.scale = j.scale * s;
            j.move = j.move + m;
        } else {
            const float w = math::vu::clamp(read<float>(l + 0xc)), keep = 1.0f - w;
            j.rotation = blend(p * keep, q * w);
            j.scale = j.scale * keep + s * w;
            j.move = j.move * keep + m * w;
        }
        j.scaled = true;
    }
};

int32_t identity(Mat4* out) {
    for (int i = 0; i < 4; ++i) out->r[i] = Vec4{i == 0 ? 1.0f : 0.0f, i == 1 ? 1.0f : 0.0f, i == 2 ? 1.0f : 0.0f, i == 3 ? 1.0f : 0.0f};
    return 1;
}

template<bool Local>
int32_t solve(uint32_t job, Mat4* out, uint32_t work, const uint8_t* bytes) {
    Pose<Local> p(bytes);
    const int32_t count = std::min<int32_t>(p.template read<int16_t>(job + job::kCount), kMaxJoints);
    if (count <= 0) return identity(out);
    const uint32_t rest = p.template read<uint32_t>(job + job::kRest);
    for (int32_t i = 0; i < count; ++i) {
        const U4 r = p.raw(rest + 16u * static_cast<uint32_t>(i));
        p.joint[i] = Joint{V4{}, kOne3, clamped(r), r[3], false};
    }
    if (p.template read<uint32_t>(job + job::kBlend) != 0) {
        p.t = math::vu::clamp(p.template read<float>(job + job::kBlend)), p.rest = 1.0f - p.t;
        p.two_keys(job, count, work);
    } else {
        p.one_key(job, count);
    }
    for (uint32_t c = p.template read<uint32_t>(job + job::kChannels); c != 0; c = p.template read<uint32_t>(c + 0x1c)) p.channel(c, static_cast<uint32_t>(count));
    for (uint32_t l = p.template read<uint32_t>(job + job::kLayers); l != 0; l = p.template read<uint32_t>(l + 8)) p.layer(l, static_cast<uint32_t>(count));

    // each joint under its parent, which comes before it
    Rows m[256];
    const Rows none{{V4{1.0f, 0.0f, 0.0f, 0.0f}, V4{0.0f, 1.0f, 0.0f, 0.0f}, V4{0.0f, 0.0f, 1.0f, 0.0f}, V4{0.0f, 0.0f, 0.0f, 1.0f}}};
    for (int32_t i = 0; i < count; ++i) {
        const uint32_t up = p.joint[i].parent, parent = index(up);
        const Rows own = matrix(p.joint[i]), &over = up != 0 && parent < static_cast<uint32_t>(i) ? m[parent] : none;
        for (int k = 0; k < 3; ++k) m[i].r[k] = rotate(over, own.r[k]);
        m[i].r[3] = transform(over, own.r[3]);
    }
    p.owns.each([&](uint32_t j) {
        if (j >= static_cast<uint32_t>(count)) return;
        for (int k = 0; k < 3; ++k) m[j].r[k] = xyz(m[j].r[k] * p.own[0][j][k], m[j].r[k]);
    });
    uint32_t bind = p.template read<uint32_t>(job + job::kBind);
    for (int32_t i = 0; i < count; ++i, bind += 0x40) {
        for (uint32_t k = 0; k < 3; ++k) store(out[i].r[k], rotate(m[i], p.load(bind + 16 * k)));
        store(out[i].r[3], transform(m[i], p.load(bind + 0x30)));
    }
    return count;
}

}  // namespace

int32_t pose_joints(uint32_t job, Mat4* out) {
    return pose_joints(job, out, 0);
}

int32_t pose_joints(uint32_t job, Mat4* out, uint32_t work) {
    return solve<false>(job, out, work, nullptr);
}

int32_t pose_snapshot(const uint8_t* bytes, uint32_t job, Mat4* out) {
    return solve<true>(job, out, 0, bytes);
}

int32_t bind_pose(uint32_t pose, uint32_t bind, int32_t count, Mat4* out) {
    if (count <= 0) return identity(out);
    for (int32_t i = 0; i < count; ++i, pose += 0x40, bind += 0x30) {
        const Rows m{{load(pose), load(pose + 16), load(pose + 32), load(pose + 48)}};
        const V4 x = load(bind), y = load(bind + 16), z = load(bind + 32);
        for (int k = 0; k < 3; ++k) store(out[i].r[k], rotate(m, V4{x[k], y[k], z[k], 0.0f}));
        store(out[i].r[3], transform(m, V4{x[3], y[3], z[3], 0.0f}));
    }
    return count;
}

}  // namespace RAC_PS2_NS::anim
