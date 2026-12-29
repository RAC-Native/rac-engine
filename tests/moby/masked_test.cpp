#include "cases.h"
#include <rac/moby/matrices.h>
#include <rac/moby/blend.h>
#include <rac/moby/capture.h>
#include <rac/moby/layout.h>
#include <rac/moby/masked.h>
#include <rac/ps2/ps2_fpu.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace RAC_PS2_NS {
namespace {
uint32_t g_stores;
uint32_t g_dma[0x100 / 4];
constexpr uint32_t kSpr = 0x70000000u, kToSpr = 0x1000d400u;
void to_spr(uint32_t from, uint32_t qwc, uint32_t &at) {
  for (uint32_t i = 0; i < qwc * 2; ++i, at += 8)
    ee_write<uint64_t>(kSpr + (at & 0x3fff), ee_read<uint64_t>(from + i * 8));
}
} // namespace
std::string disc_boot_elf_path() { return {}; }
uint32_t hw_read32(uint32_t) { return 0; } // (every transfer is over)
void hw_write32(uint32_t a, uint32_t v) {
  if (a >= 0x1000d000 && a < 0x1000d100) {
    static uint32_t dma[64];
    dma[(a - 0x1000d000) / 4] = v;
    if (a == 0x1000d000 && (v & 0x100)) {
      ++g_stores;
      for (unsigned i = 0; i < dma[8] * 16; i += 8)
        ee_write<uint64_t>(dma[4] + i,
                           ee_read<uint64_t>(kSpr + ((dma[32] + i) & 0x3fff)));
    }
    return;
  }
  if (a < kToSpr || a >= kToSpr + 0x100)
    return;
  g_dma[(a - kToSpr) / 4] = v;
  if (a != kToSpr || (v & 0x100) == 0)
    return;
  uint32_t at = g_dma[0x80 / 4];
  if ((v & 4) == 0)
    return to_spr(g_dma[0x10 / 4], g_dma[0x20 / 4], at);
  for (uint32_t tag = g_dma[0x30 / 4];; tag += 16) {
    const uint32_t w = ee_read<uint32_t>(tag);
    to_spr(ee_read<uint32_t>(tag + 4), w & 0xffff, at);
    if ((w >> 28) == 0)
      return;
  }
}
} // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;
namespace {
constexpr uint32_t object = 0x1800000, cls = object + 0x200,
                   mask = object + 0x300;
constexpr uint32_t bind = object + 0x400, frame1 = object + 0x1000,
                   frame2 = frame1 + 0x1000;
constexpr uint32_t layers = object + 0x3000, overrides = object + 0x4000;
// A layer or override can be linked before its joint is assigned. Both
// zero and a valid RAM address below the matrices have real EE storage.
// The first record beyond the array is still in the scratchpad.
constexpr uint32_t loose = object + 0x9000;
struct Inputs {
  uint64_t seed = 8543;
  uint32_t word() { return (seed = seed * 6364136223846793005ull + 1) >> 32; }
  float weight() { return float(word() % 1025) / 1024.0f; }

  void key(uint32_t f, unsigned n) {
    const unsigned scales = word() % (n + 1), moves = word() % (n + 1);
    const unsigned qwc = (n + scales + moves + 1) / 2;
    ee_write<uint16_t>(f + 6, qwc);
    ee_write<uint16_t>(f + 10, scales);
    ee_write<uint16_t>(f + 14, moves);
    for (unsigned j = 0; j < qwc * 4; ++j)
      ee_write(f + 16 + 4 * j, word() & 0xfffffffeu);
    uint32_t p = f + 16 + n * 8;
    for (unsigned count : {scales, moves}) {
      unsigned start = word() % n;
      for (unsigned j = 0; j < count; ++j, p += 8)
        ee_write<uint8_t>(p + 6, (start + j) % n);
    }
  }

  uint32_t joint(unsigned i, unsigned n) {
    const auto index = word() % n;
    switch (i % 13) {
    case 0: return 0;
    case 1: return loose;
    case 2: return kSpr + n * 64;
    default: return kSpr + index * 64;
    }
  }

  void make(int i, uint32_t anim, bool local = false) {
    const unsigned n = (!local && i % 23 == 0) ? 0 : (1 + word() % 52);
    ee_write(object + 0x24, cls);
    ee_write<uint8_t>(cls + 8, n);
    if (!n)
      return;
    ee_write(cls + 0x18, bind);
    for (unsigned j = 0; j < n; ++j) {
      for (unsigned k = 0; k < 3; ++k)
        ee_write(bind + j * 16 + k * 4, weight() * 6 - 3);
      ee_write(bind + j * 16 + 12,
               j && (word() % 4) ? kSpr + word() % j * 64 : 0u);
    }
    ee_write(anim, (i & 1) ? 0x100u : 0x10000u);
    ee_write(anim + 4, i % 3 == 0 ? 0.0f : (i % 3 == 1 ? 1.0f : weight()));
    key(frame1, n);
    key(frame2, n);
    if (local) {
      // The EE spins on the final nonzero doubleword of the bind pose
      // and the low doubleword of each final key quadword.
      ee_write(bind + n * 16 - 4, kSpr);
      for (auto f : {frame1, frame2}) {
        auto p = f + ee_read<uint16_t>(f + 6) * 16;
        ee_write(p, ee_read<uint32_t>(p) | 1u);
      }
    }
    ee_write(anim + 0x18, frame1);
    ee_write(anim + 0x1c, (i & 8) ? frame1 : frame2);
    ee_write(anim + 0x10, (i & 2) ? layers : 0u);
    ee_write(anim + 0x14, (i & 4) ? overrides : 0u);
    for (unsigned j = 0; j < 2; ++j) {
      const uint32_t l = layers + 0x400 * j, r = l + 0x40,
                     o = overrides + 64 * j;
      const auto num = 1 + word() % 6;
      ee_write<uint16_t>(l + 2, num);
      ee_write(l + 8, weight());
      ee_write(l + 0x10, r);
      ee_write(l + 0x1c, j == 0 && (i & 16) ? l + 0x400 : 0u);
      for (unsigned k = 0; k < num; ++k) {
        for (unsigned q = 0; q < 11; ++q)
          ee_write(r + 48 * k + q * 4, 2 * weight() - 1);
        ee_write(r + 48 * k + 28, (i & 1) ? 0u : word());
        ee_write(r + 48 * k + 44, joint(i + j + k, n));
      }
      ee_write<uint8_t>(o + 3, (i + j) % 2);
      ee_write(o + 4, joint(i + j, n));
      ee_write(o + 8, j == 0 && (i & 32) ? o + 64 : 0u);
      ee_write(o + 12, weight());
      for (unsigned k = 0; k < 12; ++k)
        ee_write(o + 16 + k * 4, 2 * weight() - 1);
    }
    const unsigned count = 1 + word() % n;
    for (unsigned j = 0; j < n; ++j)
      ee_write<uint8_t>(mask + j, word() & 1);
    ee_write<uint8_t>(mask + count - 1, 255);
    ee_write<uint8_t>(mask + 127, count);
  }
};

struct Memory {
  std::array<uint8_t, 0x4000> spr;
  std::array<uint8_t, 0x820> dma;
  std::array<uint8_t, 64> zero, below;
  Memory() {
    zero.fill(0x3e);
    below.fill(0x3f);
  }
  bool operator==(const Memory&) const = default;
  void append(Fingerprint &hash) const { hash.add(spr, dma, zero, below); }
  void read(uint32_t tags) {
    std::memcpy(zero.data(), ee_ram_ptr(0), zero.size());
    std::memcpy(below.data(), ee_ram_ptr(loose), below.size());
    std::memcpy(spr.data(), ee_ram_ptr(kSpr), spr.size());
    std::memcpy(dma.data(), ee_ram_ptr(tags - 16), dma.size());
  }
  void write(uint32_t tags) const {
    std::memcpy(ee_ram_ptr(0), zero.data(), zero.size());
    std::memcpy(ee_ram_ptr(loose), below.data(), below.size());
    std::memcpy(ee_ram_ptr(kSpr), spr.data(), spr.size());
    std::memcpy(ee_ram_ptr(tags - 16), dma.data(), dma.size());
  }
};

// Exercise the tag-driven DMA channel independently of the direct
// transfers. Replay both from exactly the same scratchpad and tag memory.
struct ChainTransfer {
  void chain(uint32_t tags) const {
    hw_write32(kToSpr + 0x30, tags);
    hw_write32(kToSpr + 0x80, kSpr | 0x2000u);
    hw_write32(kToSpr, 0x104);
  }
  void operator()(uint32_t off, uint32_t from, uint32_t n) const {
    hw_write32(kToSpr + 0x10, from);
    hw_write32(kToSpr + 0x20, n);
    hw_write32(kToSpr + 0x80, off);
    hw_write32(kToSpr, 0x100);
  }
};

template <class G>
int compare(EeInterpreter &ee, Fingerprint *hash, uint32_t entry, uint32_t tags,
            bool local = false, bool capture = false) {
  Inputs gen;
  Memory before, actual, expected;
  int bad = 0;
  for (int i = 0; i < 4096; ++i) {
    gen.make(i, object + G::kAnim, local);
    const uint32_t flags = (i & 15) | ((i << 2) & 0x300);
    const uint32_t slot = tags + (capture ? (flags & 15) * 0x800 : 0);
    for (auto &b : before.dma)
      b = gen.word();
    for (auto &b : before.spr)
      b = gen.word();
    before.write(slot);
    if (capture)
      moby::moby_pose_capture(
          moby::Moby<G>(object), flags, tags,
          [](uint32_t off, uint32_t from, uint32_t n) { to_spr(from, n, off); },
          [](uint32_t to, uint32_t off, uint32_t n) {
            std::memcpy(ee_ram_ptr(to), ee_ram_ptr(kSpr + off), n * 16);
          });
    else if (local)
      moby::moby_pose_eval(moby::Moby<G>(object),
                           [](uint32_t off, uint32_t from, uint32_t n) {
                             to_spr(from, n, off);
                           });
    else
      moby::moby_pose_matrices_masked(moby::Moby<G>(object), mask, tags,
                                      [](uint32_t off, uint32_t from,
                                         uint32_t n) { to_spr(from, n, off); });
    actual.read(slot);
    before.write(slot);
    if (!local) {
      moby::moby_pose_matrices_masked(moby::Moby<G>(object), mask, tags,
                                      ChainTransfer{});
      expected.read(slot);
      if (expected != actual)
        return std::fprintf(stderr, "case %d DMA chain differs\n", i), 1;
      before.write(slot);
    }
    if (hash) {
      actual.append(*hash);
      continue;
    }
    if (!ee.call(entry, {object, capture ? flags : mask}))
      return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
    expected.read(slot);
    if (actual != expected) {
      if (++bad <= 4) {
        for (unsigned j = 0; j < actual.spr.size(); ++j)
          if (actual.spr[j] != expected.spr[j]) {
            std::fprintf(stderr, "case %d SPR+%x got %02x expected %02x\n", i,
                         j, actual.spr[j], expected.spr[j]);
            break;
          }
        if (actual.zero != expected.zero || actual.below != expected.below)
          std::fprintf(stderr, "case %d loose joint differs (zero %d, below %d)\n",
                       i, actual.zero != expected.zero, actual.below != expected.below);
        if (actual.dma != expected.dma)
          std::fprintf(stderr, "case %d DMA output differs\n", i);
      }
    }
  }
  if (!hash) std::printf("%06x: %d of 4096 differ\n", entry, bad);
  return bad != 0;
}
} // namespace

namespace {
int compare_blend(EeInterpreter &ee, Fingerprint *hash, uint32_t entry, bool discard = false) {
  Inputs gen;
  Memory before, actual, expected;
  int bad = 0;
  constexpr uint32_t slot = object + 0x8000, ids = object + 0x6000;
  for (int i = 0; i < 4096; ++i) {
    gen.make(i, object + 0x20, true);
    const auto joints = ee_read<uint8_t>(cls + 8);
    const unsigned n = 1 + gen.word() % std::min<unsigned>(joints, 40);
    unsigned start = gen.word() % joints;
    for (unsigned j = 0; j < n; ++j)
      ee_write<uint8_t>(ids + j, (j + start) % joints);
    ee_write<uint16_t>(object + 2, n);
    ee_write(object + 12, ids);
    ee_write(object + 16, discard ? 0u : slot);
    ee_write(object + 20, cls);
    ee_write(object + 36, i % 3 == 0 ? 0.0f : gen.weight());
    for (auto &b : before.dma)
      b = gen.word();
    for (auto &b : before.spr)
      b = gen.word();
    before.write(slot);
    moby::moby_pose_blend(
        moby::AnimationRecord(object),
        [](uint32_t off, uint32_t from, uint32_t n) { to_spr(from, n, off); },
        [](uint32_t to, uint32_t off, uint32_t n) {
          if (to == 0) return; // the store hook can discard the DMA at 43bee0
          std::memcpy(ee_ram_ptr(to), ee_ram_ptr(kSpr + off), n * 16);
        });
    actual.read(slot);
    before.write(slot);
    if (hash) {
      actual.append(*hash);
      continue;
    }
    g_stores = 0;
    if (!ee.call(entry, {object}))
      return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
    if (g_stores != unsigned(!discard))
      return std::fprintf(stderr, "case %d DMA count differs\n",i),1;
    expected.read(slot);
    if (actual != expected) {
      if (++bad < 5) {
        for (size_t j = 0; j < actual.spr.size(); ++j)
          if (actual.spr[j] != expected.spr[j]) {
            std::fprintf(stderr, "case %d SPR+%zx differs\n", i, j);
            break;
          }
        if (actual.zero != expected.zero || actual.below != expected.below)
          std::fprintf(stderr, "case %d loose joint differs (zero %d, below %d)\n",
                       i, actual.zero != expected.zero, actual.below != expected.below);
        if (actual.dma != expected.dma)
          std::fprintf(stderr, "case %d destination differs\n", i);
      }
    }
  }
  if (!hash) std::printf("%06x: %d of 4096 differ\n", entry, bad);
  return bad != 0;
}
} // namespace
namespace {
template <class G> int compare_matrices(EeInterpreter &ee, Fingerprint *hash, uint32_t entry) {
  Inputs gen;
  Memory before, actual, expected;
  int bad = 0;
  constexpr uint32_t slot = object + 0x8000;
  for (int i = 0; i < 4096; ++i) {
    gen.make(i, object + G::kAnim, true);
    const auto joints = ee_read<uint8_t>(cls + 8);
    const unsigned n = (i & 16) ? joints : 1 + gen.word() % joints;
    for (unsigned j = 0; j < n; ++j)
      ee_write(bind + 16 * j + 12, kSpr + gen.word() % (j + 1) * 64);
    const int32_t out = (i % 5 == 1) ? -1 : (i % 5 == 2 ? 0 : int32_t(slot));
    for (auto &b : before.dma)
      b = gen.word();
    for (auto &b : before.spr)
      b = gen.word();
    before.write(slot);
    uint64_t saved[4]{};
    for (auto &word : saved) {
      const uint64_t high = gen.word();
      word = (high << 32) | gen.word();
    }
    ee.cpu().gpr[24].lo = saved[0];
    ee.cpu().gpr[24].hi = saved[1];
    ee.cpu().gpr[25].lo = saved[2];
    ee.cpu().gpr[25].hi = saved[3];
    auto next = moby::moby_pose_matrices(
        moby::Moby<G>(object), n, out, saved,
        [](uint32_t off, uint32_t from, uint32_t n) { to_spr(from, n, off); });
    actual.read(slot);
    before.write(slot);
    if (hash) {
      actual.append(*hash);
      hash->add(next);
      continue;
    }
    if (!ee.call(entry, {object, n, uint32_t(out)}))
      return std::fprintf(stderr, "%s\n", ee.error().c_str()), 2;
    expected.read(slot);
    if (actual != expected ||
        next != ee.cpu().r32(7)) {
      if (++bad < 5) {
        for (size_t j = 0; j < actual.spr.size(); ++j)
          if (actual.spr[j] != expected.spr[j]) {
            std::fprintf(stderr, "case %d SPR+%zx differs (%x vs %x)\n", i, j,
                         actual.spr[j], expected.spr[j]);
            break;
          }
        if (actual.zero != expected.zero || actual.below != expected.below)
          std::fprintf(stderr, "case %d loose joint differs (zero %d, below %d)\n",
                       i, actual.zero != expected.zero, actual.below != expected.below);
        if (actual.dma != expected.dma)
          std::fprintf(stderr, "case %d destination differs\n", i);
        if (next != ee.cpu().r32(7))
          std::fprintf(stderr, "case %d a3 differs (%x vs %x)\n", i, next,
                       ee.cpu().r32(7));
      }
    }
  }
  if (!hash) std::printf("%06x: %d of 4096 differ\n", entry, bad);
  return bad != 0;
}
} // namespace
struct Sites {
  uint32_t masked, tags, eval, capture, slots, blend, matrices;
};

template <class G>
int exercise(EeInterpreter &ee, Fingerprint *hash, const std::string &mode, Sites s) {
  if (hash || mode == "masked")
    if (int rc = compare<G>(ee, hash, s.masked, s.tags)) return rc;
  if (hash || mode == "eval")
    if (int rc = compare<G>(ee, hash, s.eval, s.tags, true)) return rc;
  if (hash || mode == "capture")
    if (int rc = compare<G>(ee, hash, s.capture, s.slots, true, true)) return rc;
  if (hash || mode == "blend") {
    if (int rc = compare_blend(ee, hash, s.blend)) return rc;
    if constexpr (G::kGame == 3)
      if (int rc = compare_blend(ee, hash, s.blend, true)) return rc;
  }
  if (hash || mode == "matrices")
    return compare_matrices<G>(ee, hash, s.matrices);
  return 0;
}

int main(int argc, char **argv) {
  init_memory();
  g_ee_null_is_ram = true;
  ps2fpu::enter_ee_rounding();
  const std::string mode = argc == 4 ? argv[3] : "masked";
  if (mode != "masked" && mode != "eval" && mode != "capture" &&
      mode != "blend" && mode != "matrices")
    return 2;
  constexpr uint64_t expected[] = {0x97d086821a9dc234, 0x97d086821a9dc234, 0x0e2aacadf273ff32};
  auto run = [&](EeInterpreter &ee, int game, Fingerprint *hash) {
    switch (game) {
    case 1: return exercise<moby::Rac1>(ee, hash, mode,
        {0x254108, 0x196f00, 0x254b58, 0x251ce8, 0x18ecc0, 0x252990, 0x2531e0});
    case 2: return exercise<moby::Rac2>(ee, hash, mode,
        {0x30c2c0, 0x1da1c0, 0x30cd20, 0x309e40, 0x1d1fc0, 0x30ab00, 0x30b358});
    case 3: return exercise<moby::Rac3>(ee, hash, mode,
        {0x43cf90, 0x1fcdc0, 0x43d9d8, 0x43aaf8, 0x1f4bc0, 0x43b7d0, 0x43c028});
    default: return 2;
    }
  };
  return run_cases(argc == 4 ? 3 : argc, argv, expected, run);
}
