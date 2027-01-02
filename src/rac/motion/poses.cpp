#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <rac/motion/poses.h>

namespace rac::motion {
namespace anim = RAC_PS2_NS::anim;
constexpr uint32_t limit = 16u << 20, per_pose = 64u << 10;
template <class T> T Poses::get(uint32_t p) const {
    T v;
    std::memcpy(&v, bytes.data() + p, sizeof v);
    return v;
}
template <class T> void Poses::put(uint32_t p, T v) {
    std::memcpy(bytes.data() + p, &v, sizeof v);
}

// Channels and layers are already evaluated overrides, independent of
// the base key clock. Advance only matching targets in consecutive jobs.
// Rebuild parent to child in pose_joints so a turn never pulls a limb
// away from its parent. The fourth scale/move words contain IDs or flags.
template <class T> T Poses::prior(uint32_t p) const {
    T v;
    std::memcpy(&v, history.data() + p, sizeof v);
    return v;
}
void Poses::change(uint32_t at, float value) {
    const auto old = get<float>(at);
    if (value == old || !std::isfinite(value)) return;
    edits.push_back({at, old});
    put(at, value);
}
void Poses::overrides(uint32_t job, uint32_t old, float fraction) {
    auto weight = [&](uint32_t a, uint32_t b) {
        const float w = get<float>(a), v = prior<float>(b);
        if (std::abs(w - v) < .5f) change(a, std::clamp(w + fraction * (w - v), 0.f, 1.f));
    };
    auto joint = [&](uint32_t a, uint32_t b) {
        if (!std::memcmp(&bytes[a], &history[b], 48)) return;
        auto q = [](const uint8_t* p) {
            glm::vec4 v;
            std::memcpy(&v, p, sizeof v);
            return v;
        };
        auto u = q(&bytes[a]), v = q(&history[b]);
        if (u != v && std::abs(glm::dot(u, u) - 1) < .01f && std::abs(glm::dot(v, v) - 1) < .01f) {
            if (glm::dot(u, v) < 0) v = -v;
            if (glm::dot(u, v) > .92f) {
                const auto next = glm::normalize(u + fraction * (u - v));
                for (int k = 0; k < 4; ++k) change(a + k * 4, next[k]);
            }
        }
        for (auto off : {16, 20, 24, 32, 36, 40}) {
            const float x = get<float>(a + off), y = prior<float>(b + off);
            const float value = x + fraction * (x - y);
            if (off < 32 ? std::abs(x - y) < .2f && value > 0 : std::abs(x - y) < 128) change(a + off, value);
        }
    };
    uint32_t a = get<uint32_t>(job + 8), b = prior<uint32_t>(old + 8);
    while (a && b) {
        const auto n = get<uint16_t>(a + 2);
        if (n != prior<uint16_t>(b + 2)) break;
        weight(a + 8, b + 8);
        auto p = get<uint32_t>(a + 16), q = prior<uint32_t>(b + 16);
        for (unsigned j = 0; j < n; ++j, p += 48, q += 48)
            if (get<uint32_t>(p + 44) == prior<uint32_t>(q + 44)) joint(p, q);
        a = get<uint32_t>(a + 28);
        b = prior<uint32_t>(b + 28);
    }
    a = get<uint32_t>(job + 12);
    b = prior<uint32_t>(old + 12);
    while (a && b) {
        if (get<uint32_t>(a + 4) == prior<uint32_t>(b + 4) && get<uint8_t>(a + 3) == prior<uint8_t>(b + 3)) {
            if (get<uint8_t>(a + 3)) weight(a + 12, b + 12);
            joint(a + 16, b + 16);
        }
        a = get<uint32_t>(a + 8);
        b = prior<uint32_t>(b + 8);
    }
}

// All links are rebased, including links inside the variable-size lists.
// Preserve 16-byte alignment for the engine's quadword reads.
struct Poses::Builder {
    Poses& poses;
    Read read;
    uint32_t start;
    uint32_t copy(uint32_t a, uint32_t n) {
        const auto at = static_cast<uint32_t>(poses.bytes.size());
        if (!n || n > per_pose || at - start > per_pose - n || at > limit - n) return 0;
        const auto* src = read(a, n);
        if (!src) return 0;
        poses.bytes.resize(at + n);
        std::memcpy(poses.bytes.data() + at, src, n);
        return at;
    }
    bool link(uint32_t field, uint32_t size) {
        const auto addr = poses.get<uint32_t>(field);
        if (addr & 15) return false;
        const auto local = copy(addr, size);
        if (!local) return false;
        poses.put(field, local);
        return true;
    }
    bool key(uint32_t d, uint32_t count) {
        const uint32_t n = poses.get<uint16_t>(d + 4) * 16u;
        const uint32_t scales = poses.get<uint16_t>(d + 8), moves = poses.get<uint16_t>(d + 12), nm = poses.get<uint16_t>(d + 14);
        if (n > 0x2000 || n < count * 8 || scales > moves || ((moves - scales) & 7) || moves + nm * 8 > n) return false;
        return link(d, n);
    }
    bool lists(uint32_t job) {
        uint32_t p = job + 8;
        for (int i = 0; poses.get<uint32_t>(p); ++i) {
            if (i >= 64 || !link(p, 32)) return false;
            const auto c = poses.get<uint32_t>(p);
            if (!link(c + 16, poses.get<uint16_t>(c + 2) * 48u)) return false;
            p = c + 28;
        }
        p = job + 12;
        for (int i = 0; poses.get<uint32_t>(p); ++i) {
            if (i >= 256 || !link(p, 64)) return false;
            p = poses.get<uint32_t>(p) + 8;
        }
        return true;
    }
};

size_t Poses::size_bytes() const {
    return bytes.size() + history.size() + (jobs.size() + previous.size()) * sizeof(Saved);
}

void Poses::reset() {
    bytes.swap(history);
    jobs.swap(previous);
    bytes.resize(16);
    jobs.clear();
}
uint32_t Poses::take(const PoseInput& input, const void* header, uint32_t count, const Key* neighbour, Read read) {
    if (!count || count > anim::kMaxJoints || !read || !header || bytes.empty() || bytes.size() > limit - 80) return 0;
    const auto job = static_cast<uint32_t>(bytes.size());
    Saved s{input, job};
    bytes.resize(job + 64);
    std::memcpy(bytes.data() + job, header, 64);
    Builder b{*this, read, job};
    bool ok = get<uint16_t>(job + 16) == count && b.link(job + 24, count * 16) && b.link(job + 28, count * 64) && b.key(job + 32, count) &&
              b.key(job + 48, count) && b.lists(job);
    if (ok && neighbour) {
        s.extra = static_cast<uint32_t>(bytes.size());
        bytes.insert(bytes.end(), neighbour->begin(), neighbour->end());
        ok = b.key(s.extra, count);
    }
    if (!ok) {
        bytes.resize(job);
        return 0;
    }
    jobs.push_back(s);
    return static_cast<uint32_t>(jobs.size());
}

int Poses::evaluate(uint32_t index, Matrix* out) const {
    if (!index || index > jobs.size()) return 0;
    return anim::pose_snapshot(bytes.data(), jobs[index - 1].start, out);
}

const char* Poses::carry(uint32_t index, uint32_t last, bool stopped, float fraction, Matrix* out, int& count) {
    count = 0;
    if (!index || index > jobs.size() || fraction <= 0 || !RAC_PS2_NS::ps2fpu::thread_chops()) return "held";
    const auto& s = jobs[index - 1];
    const auto job = s.start;
    const auto* prev = last && last <= previous.size() ? &previous[last - 1] : nullptr;
    if (prev && (s.id != prev->id || get<uint16_t>(job + 16) != prior<uint16_t>(prev->start + 16))) prev = nullptr;
    stopped |= s.overrides_only;
    float pos = s.pos;
    bool crossing = false;
    const auto end = bytes.size();
    if (s.encoded) {
        if (!prev || !prev->encoded) return "encoded-new";
        // The encoder writes a single key. Use its previous local
        // rotations as key two with a negative weight, on the short arc.
        // Never extrapolate a large turn on equipping a different item.
        const auto src = prior<uint32_t>(prev->start + 32);
        const auto size = prior<uint16_t>(prev->start + 36) * 16u;
        if (end + size > limit) return "encoded-limit";
        for (unsigned j = 0; j < get<uint16_t>(job + 16); ++j) {
            double dot = 0;
            for (int k = 0; k < 8; k += 2) dot += double(get<int16_t>(get<uint32_t>(job + 32) + j * 8 + k)) * prior<int16_t>(src + j * 8 + k);
            if (std::abs(dot) < .92 * 32768 * 32768) return "encoded-turn";
        }
        bytes.insert(bytes.end(), history.begin() + src, history.begin() + src + size);
        pos = -fraction;
    } else if (s.recorded >= 0) {
        if (s.recorded == 0) return "record-hold";
        pos += fraction * s.recorded;
    } else if (!stopped && s.observed) {
        // A separate clock drives these keys. Use the observed phase.
        if (!prev || prev->clip != s.clip) return "clip-change";
        const bool same = s.first == prev->first && s.second == prev->second;
        if (!same && s.first != prev->second) return "redirect";
        const float delta = s.pos - prev->pos + (same ? 0.f : 1.f);
        if (std::abs(delta) > 1) return "redirect";
        pos += delta * fraction;
        if (pos < 0) return "reverse";
        if (pos >= 1) {
            if (!s.extra || s.reverse) return "no-neighbour";
            crossing = true;
            pos -= 1;
        }
    } else if (!stopped && (!s.advance(fraction, pos, crossing) || (crossing && !s.extra)))
        return "clock-hold";
    edits.clear();
    if (prev && s.recorded < 0 && !s.encoded) overrides(job, prev->start, fraction);
    if (stopped && !s.encoded && s.recorded < 0 && edits.empty()) return "stationary-clock";
    // Each sample starts from the same private header and override lists.
    std::array<uint8_t, 64> original;
    auto* p = bytes.data() + job;
    std::memcpy(original.data(), p, 64);
    put(job + 4, pos);
    if (s.encoded) {
        put<uint16_t>(job + 18, 0);
        put<uint32_t>(job + 48, static_cast<uint32_t>(end));
        std::memcpy(p + 52, history.data() + prev->start + 36, 12);
    } else if (crossing) {
        put(job + 18, s.flags);
        std::memcpy(p + (s.reverse ? 48 : 32), original.data() + (s.reverse ? 32 : 48), 16);
        std::memcpy(p + (s.reverse ? 32 : 48), bytes.data() + s.extra, 16);
    }
    count = anim::pose_snapshot(bytes.data(), job, out);
    std::memcpy(p, original.data(), 64);
    bytes.resize(end);
    for (const auto& edit : edits) put(edit.at, edit.original);
    if (s.encoded) return "encoded";
    if (!edits.empty()) return "overrides";
    if (s.recorded >= 0) return "record";
    return crossing ? "boundary" : s.table ? "script" : s.blend ? "blend" : "key";
}
} // namespace rac::motion
