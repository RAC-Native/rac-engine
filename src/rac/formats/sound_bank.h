#pragma once
// rac/formats/sound_bank.h - the samples of a 989snd bank, as the four games keep a level's sounds: what a sound is made of, taken out of its
// bank. Playing a bank with its programs is rac/sound's; this only reads, and a damaged bank is refused or gives fewer samples.
//
// The file: u32 kind, u32 parts, then each part's (offset, size): the block ("SBlk") and the samples' bytes. The block, version 1 (the
// first two games) or 3 (the third, Deadlocked; 2 is laid out the same): its sounds (12 bytes each: volume, group, pan, how many steps, ..., the first step), their
// steps (version 1: 0x28 bytes with their data; later: 8 bytes, the data elsewhere). A step that plays a tone names a sample, the note it
// was recorded at and its envelope.
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace rac::formats {

struct SoundSample {
    std::uint32_t offset = 0, size = 0;  // of its blocks, up to the one that ends it, among the bank's
    std::int8_t note = 0, fine = 0;      // the note it is itself at (negative: of 48000 Hz, otherwise of 44100), and 128ths of one
    std::uint16_t adsr1 = 0, adsr2 = 0;  // the SPU2's envelope
    std::uint32_t rate = 0;              // Hz, played at the driver's middle note (60), as a sound with nothing else said
    std::vector<std::uint16_t> sounds;   // the bank's sounds that play it, in order
};
struct SoundBank {
    std::uint32_t version = 0;
    std::uint32_t sounds = 0;          // how many it has
    std::uint32_t lost = 0;            // their tones that could not be read: past the end, or a sample that never ends
    std::vector<std::uint8_t> blocks;  // the samples' bytes: the SPU2's ADPCM, 16 bytes for 28 samples
    std::vector<SoundSample> samples;  // each once, by offset, then note: a number that is the same for every reader of the same bank
};
// The length of the bank that starts at `data`, from its own table: 0, not a bank
std::size_t sound_bank_size(std::span<const std::uint8_t> data);
bool read_sound_bank(std::span<const std::uint8_t> data, SoundBank& out, std::string& error);

// A sample on its own, and as a VAG file (0x30 bytes, big endian, then its blocks), which rac/sound's streams play and every tool for the console reads:
// its rate at +0x10, its envelope at +0x1a and +0x1c. False: not one
struct Vag {
    std::uint32_t rate = 0;
    std::uint16_t adsr1 = 0, adsr2 = 0;
    std::vector<std::uint8_t> adpcm;
};
Vag take(const SoundBank& bank, const SoundSample& s);  // (one of its own)
std::vector<std::uint8_t> vag_bytes(const Vag& v);
bool read_vag(std::span<const std::uint8_t> file, Vag& out);

// 16-bit samples, the loop's not repeated. loop: where it starts, in samples (-1: it plays once)
std::vector<std::int16_t> decode_adpcm(std::span<const std::uint8_t> blocks, std::ptrdiff_t* loop = nullptr);

}  // namespace rac::formats
