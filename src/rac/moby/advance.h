#pragma once
#include <bit>
#include <rac/moby/animation.h>

namespace RAC_PS2_NS::moby {

enum class SoundAction { None, Refresh, Event };

// Values still live at a sound call or when returning to a translated
// caller. The native callers only consume the action and event number.
struct Advance {
    SoundAction action = SoundAction::None;
    uint32_t sound, flags = 0, event = 0;
    uint32_t sequence, target, key, next, old_key, animation = 0;
    float old_time, time;
    int64_t projected = 0;
    bool stepped = false, backward = false, tested = false;
    int32_t before = 0, now = 0, remaining = 0;
    uint32_t cursor = 0;
};

inline int32_t time_bits(float t) { return std::bit_cast<int32_t>(t); }

// 250480 / 307f98 / 4389d8. The snap and the continuation conditions
// compare signed float encodings (including negative zero). A step
// converts its remainder to seconds before applying the next rate.
template <class G, class Math>
Advance moby_anim_advance(Moby<G> m, uint32_t counter, const Math& math) {
    const Animation<G> a(m);
    Advance s{};
    s.sequence = a.sequence(0);
    s.target = a.sequence(1);
    s.sound = ee_read<uint32_t>(m.address() + G::kAnim + 0x2c) & 0xffffffu;
    auto finish = [&] {
        a.playback() = s.flags;
        if ((s.sound & 0xffff) != 0xffff &&
            ((s.sound & 0xff00) != 0xff00 || ((m.address() >> 8) & 3) == (ee_read<uint32_t>(counter) & 3)))
            s.action = SoundAction::Refresh;
        return s;
    };
    float rate = a.time();
    if (!time_bits(rate)) return finish();
    const float speed = ee_read<float>(m.address() + G::kAnim + 8);
    s.time = s.old_time = a.elapsed();
    s.key = s.old_key = a.key(0);
    s.next = a.key(1);
    if (!time_bits(speed)) return finish();
    s.stepped = true;
    s.time = s.sequence == s.target ? math.advance(s.time, speed, rate) : math.add(s.time, rate);
    s.projected = time_bits(s.time);
    s.animation = ee_read<uint32_t>(a.slot(1) + 0x48);
    const auto count = [&] { return ee_read<uint8_t>(s.animation + 0x10); };
    const auto frame = [&](uint32_t key) { return ee_read<uint32_t>(s.animation + 0x1c + 4 * key); };
    if (s.projected >= 0x3f7f0000 && s.projected <= 0x3f808000) s.time = 1;
    s.backward = s.projected < 0;
    const bool forward = time_bits(s.time) >= 0x3f800000;
    if (!forward && !s.backward) {
        a.elapsed() = s.time;
    } else {
        do {
            s.flags |= 1;
            uint32_t left, right;
            if (forward) {
                s.time = math.sub(s.time, 1);
                s.key = s.next++;
                left = a.frame(1);
                if (s.sequence != s.target) {
                    auto events = ee_read<uint8_t>(s.animation + 0x12);
                    if constexpr (G::kStartEvents) {
                        if (ee_read<uint8_t>(m.address() + 0x7e) & 4) events = 0;
                    }
                    a.flags() = events;
                    s.sequence = s.target;
                    s.sound = 0xffff;
                    if constexpr (G::kStartEvents) {
                        s.sound |= uint32_t(events) << 16;
                        s.old_key = 0;
                        if (!(ee_read<uint8_t>(m.address() + 0x7e) & 4)) s.old_time = 0;
                    }
                }
                if (s.next >= count()) {
                    s.next = 0;
                    s.flags |= 2;
                }
                right = frame(s.next);
                a.sequence(0) = s.sequence;
            } else {
                s.next = s.key;
                if (!s.key) {
                    s.key = count();
                    s.flags |= 2;
                }
                left = frame(--s.key);
                right = a.frame(0);
            }
            s.time = math.div(s.time, rate);
            rate = ee_read<float>(s.animation + 0x18);
            if (!time_bits(rate)) rate = ee_read<float>(left);
            s.time = math.mul(s.time, rate);
            if (s.backward) s.time = math.add(s.time, 1);
            a.key(0) = s.key;
            a.key(1) = s.next;
            a.frame(0) = left;
            a.frame(1) = right;
            a.time() = rate;
            a.elapsed() = s.time;
        } while (forward ? time_bits(s.time) > 0x3f800000 : time_bits(s.time) < 0);
    }
    a.playback() = s.flags;
    if (s.sound == 0xffff) return s;
    if (s.sequence != s.target) return finish();

    // Events follow the frame table, timed in sixteenths of a frame.
    // Only the first in (before, now] is delivered.
    s.tested = true;
    s.remaining = s.sound >> 16;
    if (s.remaining) {
        s.now = int32_t(s.key * 16 + math.truncate(math.mul(s.time, 16)));
        s.before = int32_t(s.old_key * 16 + math.truncate(math.mul(s.old_time, 16)));
        s.cursor = s.animation + 4 * count();
        if (s.now > s.before) {
            while (s.remaining-- > 0) {
                const int32_t tick = ee_read<uint16_t>(s.cursor + 0x1e);
                s.cursor += 4;
                if (tick <= s.before || tick > s.now) continue;
                s.event = ee_read<uint16_t>(s.cursor + 0x18);
                s.action = SoundAction::Event;
                return s;
            }
        }
    }
    return finish();
}

}  // namespace RAC_PS2_NS::moby
