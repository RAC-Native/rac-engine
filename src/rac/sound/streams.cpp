// rac/sound/streams.cpp: see streams.h. The rules are 989snd.irx's, as rac1's and rac3's runtimes found them (their snd989_stream.cpp)
#include "streams.h"

#include "game/sound/989snd/player.h"
#include "game/sound/989snd/util.h"
#include "game/sound/common/voice.h"

#include <algorithm>
#include <cstring>

namespace rac::sound {
namespace {
constexpr std::uint32_t kHeader = 0x30, kBlock = 16, kTurn = 0x800;

std::uint32_t be32(const std::uint8_t* p) {
    return std::uint32_t{p[0]} << 24 | std::uint32_t{p[1]} << 16 | std::uint32_t{p[2]} << 8 | p[3];
}
std::int32_t time_of(std::uint64_t samples, std::uint32_t rate) {  // (the driver's arithmetic)
    if (rate == 0) return 0;
    const auto s = static_cast<std::uint32_t>(samples);
    return static_cast<std::int32_t>((s / rate << 10) + ((s % rate) << 10) / rate);
}
bool in(std::uint32_t groups, int group) { return group >= 0 && group < 32 && (groups >> group & 1u) != 0; }
snd::VolPair voice_volume(snd::Player& player, int volume, int pan, int group) {
    const std::int32_t v = 127 * 258 * volume / 0x7f * 127 / 0x7f;
    if (v == 0) return {0, 0};
    pan = (pan % 360 + 360) % 360;
    pan = pan >= 270 ? pan - 270 : pan + 90;
    const snd::VolPair& t = snd::normalPanTable[pan < 180 ? pan : pan - 180];
    std::int32_t l = t.left * v / 0x3fff, r = t.right * v / 0x3fff;
    if (pan >= 180) std::swap(l, r);
    const auto grouped = [&](std::int32_t x) {
        const auto s = static_cast<s16>(x);
        return static_cast<s16>((group < 0 ? s : player.AdjustVolToGroup(s, group)) >> 1);
    };
    return {grouped(l), grouped(r)};
}
}  // namespace

// ---- Reader

Reader::Reader(StreamSource source, std::size_t pages_kept) : source_(std::move(source)), kept_(std::max<std::size_t>(pages_kept, 4)), thread_([this] { run(); }) {}

Reader::~Reader() {
    {
        const std::scoped_lock held(lock_);
        stop_ = true;
    }
    asked_.notify_all();
    thread_.join();
}

void Reader::ask(std::uint64_t number, bool first) {
    const auto [it, fresh] = pages_.try_emplace(number);
    it->second.used = ++clock_;
    if (it->second.page != nullptr) return;
    if (!fresh && first) {  // (before those nobody waits for; not in the queue: being read)
        const auto q = std::find(queue_.begin(), queue_.end(), number);
        if (q == queue_.end() || q == queue_.begin()) return;
        queue_.erase(q);
        queue_.push_front(number);
    } else if (fresh) {
        first ? queue_.push_front(number) : queue_.push_back(number);
        asked_.notify_one();
    }
}

void Reader::will_need(std::uint64_t at, std::uint64_t bytes) {
    if (at >= source_.bytes || bytes == 0) return;
    const std::uint64_t last = (at + std::min(bytes, source_.bytes - at) - 1) / kPage;
    const std::scoped_lock held(lock_);
    for (std::uint64_t n = at / kPage; n <= last; ++n) ask(n, false);
}

std::shared_ptr<const Reader::Page> Reader::page(std::uint64_t at) {
    if (at >= source_.bytes) return nullptr;
    const std::uint64_t n = at / kPage;
    std::unique_lock held(lock_);
    ask(n, true);
    auto it = pages_.find(n);
    if (it->second.page != nullptr) return it->second.page;
    ++waits_;
    read_.wait(held, [&] { return (it = pages_.find(n)) == pages_.end() || it->second.page != nullptr; });
    return it == pages_.end() ? nullptr : it->second.page;
}

void Reader::run() {
    std::unique_lock held(lock_);
    for (;;) {
        asked_.wait(held, [&] { return stop_ || !queue_.empty(); });
        if (stop_) return;
        const std::uint64_t n = queue_.front(), at = n * kPage;
        queue_.pop_front();
        held.unlock();
        auto page = std::make_shared<Page>();
        page->bytes.resize(static_cast<std::size_t>(std::min<std::uint64_t>(kPage, source_.bytes - at)));
        const bool ok = source_.read && source_.read(at, page->bytes.data(), page->bytes.size());
        held.lock();
        if (ok) pages_[n].page = std::move(page);
        else pages_.erase(n);
        while (pages_.size() > kept_) {  // the longest unused goes; not this one, nor those asked for
            auto old = pages_.end();
            for (auto i = pages_.begin(); i != pages_.end(); ++i)
                if (i->first != n && i->second.page != nullptr && (old == pages_.end() || i->second.used < old->second.used)) old = i;
            if (old == pages_.end()) break;
            pages_.erase(old);
        }
        read_.notify_all();
    }
}

// ---- Streams

Streams::Streams(std::shared_ptr<Reader> reader, snd::Player& player, StreamRules rules) : reader_(std::move(reader)), player_(player), rules_(rules) {}
Streams::~Streams() { stop_all(); }

void Streams::init(std::uint32_t count, std::uint32_t buffer_bytes) {
    stop_all();
    buffer_ = std::max(buffer_bytes / 0x1000, 2u) * 0x1000;
    streams_.clear();
    streams_.resize(std::min(count, 64u));
}

void Streams::restart() {
    const std::size_t n = streams_.size();
    stop_all();
    streams_.clear();
    streams_.resize(n);
}

const Streams::Stream* Streams::find(std::uint32_t handle) const {
    if ((handle >> 24 & 0x1f) != 4) return nullptr;
    const std::uint32_t i = handle >> 16 & 0xff;
    return i < streams_.size() && streams_[i].handle == handle ? &streams_[i] : nullptr;
}

bool Streams::bytes(Side& s, std::uint64_t at, void* to, std::size_t n) {
    auto* out = static_cast<std::uint8_t*>(to);
    while (n != 0) {
        const std::uint64_t number = at / Reader::kPage;
        if (s.page == nullptr || s.page_at != number) {
            s.page = reader_->page(at);
            s.page_at = number;
            if (s.page == nullptr) return false;
        }
        const auto from = static_cast<std::size_t>(at % Reader::kPage);
        if (from >= s.page->bytes.size()) return false;
        const std::size_t k = std::min(n, s.page->bytes.size() - from);
        std::memcpy(out, s.page->bytes.data() + from, k);
        out += k, at += k, n -= k;
    }
    return true;
}

bool Streams::open(Side& s, const Part& part) {
    std::uint8_t h[kHeader];
    if (!bytes(s, part.at, h, sizeof h) || std::memcmp(h, "VAGp", 4) != 0) return false;
    s.part = part;
    s.size = be32(h + 0xc);
    s.rate = be32(h + 0x10);
    s.pitch = static_cast<std::uint32_t>((std::uint64_t{s.rate << 12} * 0x057619f1u) >> 42);  // (rate * 4096 / 48000)
    s.interleaved = rules_.interleaved && h[0x1e] == 2;
    s.silent = false;
    s.cursor = 0;
    s.part_base = s.copied;
    return true;
}

std::uint64_t Streams::data_at(const Side& s, std::uint32_t byte) const {
    const std::uint64_t base = s.part.at + kHeader;
    if (!s.interleaved) return base + byte;
    return base + std::uint64_t{byte / kTurn} * kTurn * 2 + (s.part.channel != 0 ? kTurn : 0) + byte % kTurn;
}

// The half's next blocks. A VAG's end goes on to its start or to the next one; with none, a block that ends the voice, then silence
void Streams::fill(Side& s, int half) {
    const std::size_t words = s.buffer.size() / 2;
    std::uint16_t* to = s.buffer.data() + static_cast<std::size_t>(half) * words;
    for (std::size_t w = 0; w < words; w += kBlock / 2) {
        std::uint8_t block[kBlock] = {};
        bool last = false;
        if (!s.over) {
            while (s.cursor + kBlock > s.size) {
                if (s.part.loop) {
                    s.cursor = 0;
                    s.part_base = s.copied;
                    if (s.size < kBlock) break;
                } else if (!s.queue.empty()) {
                    const Part next = s.queue.front();
                    s.queue.pop_front();
                    if (!open(s, next)) break;
                } else {
                    break;
                }
            }
            if (s.cursor + kBlock > s.size || (!s.silent && !bytes(s, data_at(s, s.cursor), block, kBlock))) {
                std::memset(block, 0, sizeof block);
                block[1] = 1;
                s.over = last = true;
            } else {
                block[1] = 0;
                s.cursor += kBlock;
                s.copied += kBlock;
            }
        }
        if (!last) {  // round the buffer
            if (half == 0 && w == 0) block[1] |= 4;
            if (half == 1 && w + kBlock / 2 >= words) block[1] |= 3;
        }
        std::memcpy(to + w, block, kBlock);
    }
    look_ahead(s);
}

void Streams::look_ahead(const Side& s) {
    if (s.over || s.silent) return;
    const std::uint64_t ahead = std::max<std::uint64_t>(buffer_, Reader::kPage) * (s.interleaved ? 2 : 1);
    const std::uint32_t left = s.size > s.cursor ? s.size - s.cursor : 0;
    reader_->will_need(data_at(s, s.cursor), std::min<std::uint64_t>(ahead, std::uint64_t{left} * (s.interleaved ? 2 : 1)));
    if (left >= ahead) return;
    if (s.part.loop) reader_->will_need(s.part.at, ahead);
    else if (!s.queue.empty()) reader_->will_need(s.queue.front().at, ahead);
}

void Streams::apply(Stream& s) {
    if (!s.left.voice) return;
    Side* r = s.right.get();
    if (s.paused || s.group_paused) {
        for (Side* x : {&s.left, r})
            if (x != nullptr) x->voice->SetVolume(0, 0), x->voice->SetPitch(0);
        return;
    }
    const snd::VolPair v = voice_volume(player_, s.volume, s.pan, s.group);
    const auto left = static_cast<u16>(v.left), right = static_cast<u16>(v.right);
    s.left.voice->SetVolume(left, r == nullptr ? right : u16{0});
    if (r != nullptr) r->voice->SetVolume(0, right);
    for (Side* x : {&s.left, r}) {
        if (x == nullptr) continue;
        x->voice->SetPlace(r == nullptr && in(rules_.centre, s.group) ? snd::Voice::Place::Centre : snd::Voice::Place::Front, s.pan);
        x->voice->SetPitch(static_cast<u16>(x->pitch));
    }
}

void Streams::free(Stream& s) {
    for (Side* x : {&s.left, s.right.get()})
        if (x != nullptr && x->voice) x->voice->Stop();
    s.left = {};
    s.right.reset();
    s.handle = 0;
}

std::uint32_t Streams::play(const Vag& vag, int volume, int pan, int group, bool paused, bool reverb) {
    return start(vag, volume, pan, group, paused, reverb, false);
}

std::uint32_t Streams::start(const Vag& vag, int volume, int pan, int group, bool paused, bool reverb, bool or_silent) {
    const auto slot = std::find_if(streams_.begin(), streams_.end(), [](const Stream& s) { return s.handle == 0; });
    if (slot == streams_.end()) return 0;
    Stream& s = *slot;
    const std::uint32_t handle = 0x04000000u | static_cast<std::uint32_t>(slot - streams_.begin()) << 16 | ++s.serial;
    reader_->will_need(vag.at, kHeader + buffer_);
    if (vag.right != 0) reader_->will_need(vag.right, kHeader + buffer_);
    s.left = {};
    s.right.reset();
    const bool there = open(s.left, {vag.at, 0, vag.loop});
    if (!there) {
        if (!or_silent) return 0;
        // (as long as a short line, over after once: a game asks whether it started, and how long is left, before it is over)
        s.left.part = {vag.at, 0, false};
        s.left.silent = true;
        s.left.rate = 48000, s.left.pitch = 0x1000;
        s.left.size = s.left.rate / 2 / 28 * kBlock;
    }
    if (there && (vag.right != 0 || s.left.interleaved)) {
        auto r = std::make_unique<Side>();
        if (open(*r, {vag.right != 0 ? vag.right : vag.at, 1, vag.loop})) s.right = std::move(r);
    }
    s.handle = handle;
    s.volume = volume, s.pan = pan, s.group = group;
    s.paused = paused, s.group_paused = false;
    s.started = rules_.started_at_once;
    s.half = 0, s.played = 0;
    for (Side* x : {&s.left, s.right.get()}) {
        if (x == nullptr) continue;
        // The mix may hold the voice a little longer than the stream: the buffer goes with it
        struct Sound {
            snd::Voice voice;
            std::vector<std::uint16_t> buffer;
        };
        const auto sound = std::make_shared<Sound>();
        sound->buffer.assign(buffer_ / 4, 0);  // (words; the driver keeps half of it for the disc)
        x->buffer = sound->buffer;
        x->voice = std::shared_ptr<snd::Voice>(sound, &sound->voice);
        fill(*x, 0);
        fill(*x, 1);
        x->voice->SetAsdr1(0x000f);
        x->voice->SetAsdr2(0x1fc0);
        x->voice->SetSample(x->buffer.data());
        x->voice->SetReverb(reverb);
    }
    apply(s);
    for (Side* x : {&s.left, s.right.get()}) {  // (the second's voice is chosen with the first's taken)
        if (x == nullptr) continue;
        player_.AllocVoice(*x->voice, group, 0x7f);
        x->voice->KeyOn();
        std::shared_ptr<snd::Voice> voice = x->voice;
        player_.SubmitVoice(voice);
    }
    return handle;
}

bool Streams::queue(std::uint32_t handle, const Vag& vag) {
    Stream* s = find(handle);
    if (s == nullptr) return false;
    s->left.queue.push_back({vag.at, 0, vag.loop});
    if (s->right) s->right->queue.push_back({vag.right != 0 ? vag.right : vag.at, 1, vag.loop});
    look_ahead(s->left);
    if (s->right) look_ahead(*s->right);
    return true;
}

void Streams::stop(std::uint32_t handle) {
    if (Stream* s = find(handle)) free(*s);
}
void Streams::stop_all() {
    for (Stream& s : streams_)
        if (s.handle != 0) free(s);
}
void Streams::pause(std::uint32_t handle, bool paused) {
    if (Stream* s = find(handle)) s->paused = paused, apply(*s);
}
void Streams::pause_groups(std::uint32_t groups, bool paused) {
    for (Stream& s : streams_)
        if (s.handle != 0 && in(groups, s.group)) s.group_paused = paused, apply(s);
}
void Streams::set_volume(std::uint32_t handle, int volume) {
    if (Stream* s = find(handle)) s->volume = volume, apply(*s);
}
void Streams::set_pan(std::uint32_t handle, int pan) {
    if (Stream* s = find(handle)) s->pan = pan, apply(*s);
}
void Streams::group_volume(std::uint32_t groups) {
    for (Stream& s : streams_)
        if (s.handle != 0 && in(groups, s.group)) apply(s);
}
bool Streams::started(std::uint32_t handle) const {
    const Stream* s = find(handle);
    return s != nullptr && s->started;
}

Streams::Time Streams::time(std::uint32_t handle) const {
    const Stream* s = find(handle);
    if (s == nullptr) return {};
    const Side& l = s->left;
    std::uint64_t b = s->played;
    if (rules_.time_by_halves) {
        b = static_cast<std::uint32_t>(b % std::max(l.size, 1u));
    } else {
        const auto words = static_cast<std::uint32_t>(l.buffer.size());
        b += std::uint64_t{l.voice->GetNax() % words % (words / 2)} * 2;
        b = b < l.part_base ? 0 : std::min<std::uint64_t>(b - l.part_base, l.size != 0 ? l.size : ~0ull);
    }
    return {time_of(b / kBlock * 28, l.rate), time_of(std::uint64_t{l.size} / kBlock * 28, l.rate)};
}

void Streams::update() {
    std::uint32_t sounding = 0;
    for (Stream& s : streams_) {
        if (s.handle == 0) continue;
        if (s.left.voice->Dead()) {  // it played its last block
            free(s);
            continue;
        }
        const auto words = static_cast<std::uint32_t>(s.left.buffer.size()) / 2;
        const int half = s.left.voice->GetNax() >= words ? 1 : 0;
        if (half != s.half) {  // the one the voice left
            fill(s.left, s.half);
            if (s.right) fill(*s.right, s.half);
            s.played += words * 2;
            s.half = half;
        }
        if (!s.paused && !s.group_paused && s.group >= 0 && s.group < 32) sounding |= 1u << s.group;
    }
    player_.SetStreamSounding(sounding);
}

void Streams::vsync() {
    for (Stream& s : streams_)
        if (s.handle != 0) s.started = true;
}

void Streams::gain(int volume, int pan, int group, float& left, float& right) const {
    const snd::VolPair v = voice_volume(player_, volume, pan, group);
    left = static_cast<float>(v.left) / 16384.0f;  // (the SPU2's: the register << 1, of 0x8000)
    right = static_cast<float>(v.right) / 16384.0f;
}

std::vector<Streams::Playing> Streams::list() const {
    std::vector<Playing> out;
    for (const Stream& s : streams_)
        if (s.handle != 0) out.push_back({s.handle, s.group, s.left.part.at, s.paused || s.group_paused});
    return out;
}

bool Streams::command(std::uint32_t id, const std::uint32_t* a, std::int32_t& result) {
    constexpr std::uint64_t kSector = 2048;
    const bool ours = (a[0] >> 24 & 0x1f) == 4;
    result = 0;
    switch (id) {
    case 0x2a: init(a[0], a[1]), result = 1; return true;
    case 0x2c: {  // sector, the right channel's, volume : offset, pan : -, group, after which, flags
        const std::uint32_t flags = a[6], offset = a[2] & 0xffff;
        const Vag vag{a[0] * kSector + offset, a[1] != 0 ? a[1] * kSector + offset : 0, (flags & 4) != 0};
        if (a[5] != 0) {
            if (queue(a[5], vag)) return result = 1, true;
            if ((flags & 0x10) != 0) return true;
        }
        const int volume = static_cast<std::int16_t>(a[2] >> 16), pan = static_cast<std::int16_t>(a[3] >> 16);
        // (a place without a VAG: a silent stream, not 0, which the games take as "ask again")
        result = static_cast<std::int32_t>(start(vag, volume * 127 >> 10, pan == -1 || pan == -2 ? 0 : pan, static_cast<int>(a[4]), (flags & 1) != 0, (flags & 2) != 0, true));
        return true;
    }
    case 0x13:
    case 0x14:
        if (!ours) return false;
        [[fallthrough]];
    case 0x2d:
    case 0x2e: pause(a[0], id == 0x2d || id == 0x13); return true;
    case 0x15:
        if (!ours) return false;
        [[fallthrough]];
    case 0x2f: stop(a[0]); return true;
    case 0x16:
    case 0x17: pause_groups(a[0], id == 0x16); return false;
    case 0x19:
        if (ours && playing(a[0])) result = static_cast<std::int32_t>(a[0]);
        return ours;
    case 0x21: {
        if (!ours) return false;
        Stream* s = find(a[0]);
        if (s == nullptr) return true;
        const auto volume = static_cast<std::int32_t>(a[2]), pan = static_cast<std::int32_t>(a[3]);
        if ((a[1] & 1) != 0) s->volume = std::min(volume < 0 ? -volume : volume * 127 >> 10, 0x7f);
        if ((a[1] & 6) == 2) s->pan = pan == -1 ? 0 : pan;
        apply(*s);  // (with neither too: a VAG's own rate is heard from the first time it is applied, the one before's until then)
        result = static_cast<std::int32_t>(a[0]);
        return true;
    }
    case 0x30:
    case 0x31:
    case 0x32: {
        const Time t = time(a[0]);
        result = id == 0x30 ? t.played : id == 0x31 ? t.length : t.length - t.played;
        return true;
    }
    case 0x34: stop_all(); return true;
    case 0x4f: result = !playing(a[0]) ? -1 : started(a[0]) ? 1 : 0; return true;
    default: return false;
    }
}

}  // namespace rac::sound
