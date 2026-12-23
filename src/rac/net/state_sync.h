#pragma once
// rac/net/state_sync.h - a game's state in pages: the desync check's hash and a joining guest's transfer (docs/online.md 9.23).
//
// A guest that joins a running game is given the host's state: it sends one hash per page of its own, the host answers with
// the pages that differ, the guest writes them and checks the whole state's hash. The same hash, every N ticks, is
// Lockstep's desync check. The pages are the game's (rac1: the EE's RAM, then the scratchpad); everything else here is the
// engine's, made from rac1's net_play (2026-12-11) byte for byte:
//   - a page is kStatePage bytes; its hash (state_page_hash) is a 64-bit FNV-1a over its 8-byte words with a fold
//     (h ^= h >> 29) after each: the rollback probe's and RAC1_RAMHASH's;
//   - the state's hash is FNV-1a over the pages' hashes in order (kStateHashSeed, state_hash_step);
//   - the hash list is u32 n, then n x u64 (little-endian);
//   - a pages block is u32 k, then k x (u32 page, kStatePage bytes); at most kStatePagesPerBlock pages a block (16 MiB,
//     the Session's block limit);
//   - a packed block (engine.state_pack agreed with that peer: Session::state_pack_with) is u32 k | kStatePackedBlock, then
//     k x (u32 page, u32 size, size bytes): the page packed by state_pack.h, or (size kStatePage) raw where packing does not
//     shrink it. Each page stands alone: a bad one is skipped and the rest still apply. state_pages_apply reads both.
// The game gives a StateSource: the page count, each page's bytes, and its flush / import (state kept outside the pages,
// written into them before a hash or a send and read back after the pages change: rac1's sim_state). A page whose number
// is past the count is skipped by the guest but still counted, so a short host is caught by the count check.
#include <array>
#include <map>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace rac::net {

inline constexpr size_t kStatePage = 4096;
inline constexpr uint32_t kStatePagesPerBlock = 4000;
inline constexpr uint64_t kStateHashSeed = 1469598103934665603ull;
inline constexpr uint32_t kStatePackedBlock = 0x80000000u;  // (a packed block's count's top bit)

struct StateSource {
    uint32_t pages = 0;
    std::function<uint8_t*(uint32_t)> page;  // page p's kStatePage bytes, p < pages
    std::function<void()> flush;             // optional: outside state into the pages
    std::function<void()> import;            // optional: outside state back from the pages
};

// Optional strict staging for a single transaction. swap() is its own
// inverse. Retain the journal through the final commit or abort decision.
struct StateJournal {
    std::map<uint32_t, std::array<uint8_t, kStatePage>> pages;
    bool stage(uint32_t count, const std::vector<std::vector<uint8_t>>& blocks, uint32_t expected);
    void swap(const StateSource& source);
};

uint64_t state_page_hash(const uint8_t* page);
inline uint64_t state_hash_step(uint64_t h, uint64_t page_hash) { return (h ^ page_hash) * 1099511628211ull; }

// the source flushed, then every page's hash combined
uint64_t state_hash(const StateSource& s);

// the source flushed, then u32 pages and each page's hash appended to out (the guest's request)
void state_page_hashes(const StateSource& s, std::vector<uint8_t>& out);

// the pages whose hash differs from hashes[] (n of them, little-endian u64 each: a request's list after its count); pages
// past n, s.pages or the size bytes there are at hashes are not looked at. No flush: the host flushed once for all its guests
std::vector<uint32_t> state_pages_differing(const StateSource& s, const uint8_t* hashes, size_t size, uint32_t n);
// the same for a caller that has already checked that n hashes are there
inline std::vector<uint32_t> state_pages_differing(const StateSource& s, const uint8_t* hashes, uint32_t n) {
    return state_pages_differing(s, hashes, static_cast<size_t>(n) * 8, n);
}

// pages[at .. at + k) as one block (k = min(per_block, pages.size() - at))
std::vector<uint8_t> state_pages_block(const StateSource& s, const std::vector<uint32_t>& pages, size_t at,
                                       uint32_t per_block = kStatePagesPerBlock);

// the same pages packed, for a peer that agreed engine.state_pack
std::vector<uint8_t> state_pages_block_packed(const StateSource& s, const std::vector<uint32_t>& pages, size_t at,
                                              uint32_t per_block = kStatePagesPerBlock);

// a block's pages written (those within s.pages), raw or packed; returns the entries read, the ones skipped included (a
// packed page that does not unpack to a whole page is skipped: the state's hash check after the transfer catches it)
uint32_t state_pages_apply(const StateSource& s, const uint8_t* block, size_t size);

}  // namespace rac::net
