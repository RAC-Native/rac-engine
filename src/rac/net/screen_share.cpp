// rac::net's ScreenShare (screen_share.h): message types 36 .. 39 on the Session.
#include "screen_share.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace rac::net {

namespace {

// (a message may grow: a reader takes what it knows and leaves the rest)
enum : uint32_t {
    kSay = 36,      // guest -> host, reliable: u8 what (kHello, kOffer, kWatch), u8 whom, u8 on; since version 2 then
                    //   kHello: u8 version; kOffer: u8 most (ScreenQuality), u8 flags (kSmooth); kWatch: u8 most
    kState = 37,    // host -> guest, reliable: u8 what: kSharing: u8 n, n x (u8 member, u8 watchers, u8 each); since version 2 then
                    //   u8 the host's version, n x (u8 most, u8 flags (kSmooth, kChoice));
                    //   kWanted, to one that shares: u16 kbit/s of the first two layers, 0: not wanted; since version 2 then
                    //   u8 n, n x u16: the layers from the third on
    kPicture = 38,  // the one that shares -> host -> watchers, unreliable: u8 member, u8 layer, a packet of screen/codec.h
    kReport = 39,   // watcher -> host -> the one that shares, unreliable: u8 member, u8 layer, u8 flags (kAll, kSlow), u8 packets
                    //   lost of 100, u16 the last picture, u8 n (u16 from the third layer on), n bytes: its blocks that are not right
};
enum : uint8_t { kHello = 1, kOffer = 2, kWatch = 3 };
enum : uint8_t { kSharing = 1, kWanted = 2 };
enum : uint8_t { kAll = 1, kSlow = 2 };
enum : uint8_t { kSmooth = 1, kChoice = 2 };
constexpr uint8_t kVersion = 2;

constexpr double kOverhead = 44;             // a message's own bytes, the packet's and UDP's, about
constexpr double kPace = 1.4;                // how much faster than the rate a picture leaves
constexpr double kNotesAtOnce = 120;         // messages of one screen
constexpr double kShownAtOnce = 8;           // pictures of one screen rebuilt
constexpr size_t kMostWaiting = 400;         // packets of one screen not yet decoded
constexpr int kStartKbps = 900;              // over the internet a rate begins no higher, and rises fast until its line's limit is met
constexpr double kBits = 0.07;               // a pixel's, 30 times a second: with fewer the picture is made smaller
constexpr uint64_t kSecond = 1'000'000;

double seconds(uint64_t from, uint64_t to) { return to > from ? static_cast<double>(std::min(to - from, 2 * kSecond)) / 1e6 : 0; }
template <class V, class T>
void erase_value(V& v, const T& x) {
    v.erase(std::remove(v.begin(), v.end(), x), v.end());
}
template <class V, class T>
bool has(const V& v, const T& x) {
    return std::find(v.begin(), v.end(), x) != v.end();
}

const ScreenLayer& layer(size_t i) { return kScreenLayers[i]; }
int rate_of(size_t i, bool smooth) { return layer(i).per_second * (smooth && layer(i).smooth ? 2 : 1); }
int most_kbps(size_t i, bool smooth) { return smooth && layer(i).smooth ? layer(i).kbps * 3 / 2 : layer(i).kbps; }
double notes_a_second(int kbps) { return std::max(220.0, kbps * 125 / 500.0); }  // (half as many again as a rate needs)
ScreenQuality quality_of(uint8_t v) { return v >= 1 && v < kScreenQualities ? static_cast<ScreenQuality>(v) : ScreenQuality::kHigh; }
ScreenQuality lower(ScreenQuality q, int steps) { return static_cast<ScreenQuality>(std::max(static_cast<int>(q) - steps, static_cast<int>(ScreenQuality::kSaver))); }
uint8_t layer_of(ScreenQuality q) {
    switch (q) {
    case ScreenQuality::kSaver: return kScreenSaver;
    case ScreenQuality::kLow: return kScreenLow;
    case ScreenQuality::kMedium: return kScreenMedium;
    case ScreenQuality::kBest: return kScreenBest;
    default: return kScreenHigh;
    }
}
ScreenQuality quality_in(size_t i) {
    switch (i) {
    case kScreenSmall:
    case kScreenSaver: return ScreenQuality::kSaver;
    case kScreenMedium: return ScreenQuality::kMedium;
    case kScreenHigh: return ScreenQuality::kHigh;
    case kScreenBest: return ScreenQuality::kBest;
    default: return ScreenQuality::kLow;
    }
}
// an address of a home's own network, or this machine's
bool own_network(const Address& a) {
    const uint8_t* b = a.bytes;
    if (a.family == Address::Family::kLoopback) return true;
    if (a.family == Address::Family::kIpv6) {
        static constexpr uint8_t kMapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
        if (std::memcmp(b, kMapped, 12) == 0) b += 12;
        else return (b[0] & 0xfe) == 0xfc || (b[0] == 0xfe && (b[1] & 0xc0) == 0x80) || (b[15] == 1 && std::all_of(b, b + 15, [](uint8_t v) { return v == 0; }));
    } else if (a.family != Address::Family::kIpv4) {
        return false;
    }
    return b[0] == 10 || b[0] == 127 || (b[0] == 172 && (b[1] & 0xf0) == 16) || (b[0] == 192 && b[1] == 168) || (b[0] == 169 && b[1] == 254);
}

// a picture's size for a screen of that shape: `area`, or no more than the screen has
void fit_screen(float aspect, int area, int has, int& w, int& h) {
    const int shape = static_cast<int>(aspect * 1000);
    screen::fit_size(shape, 1000, area, w, h);
    if (static_cast<int64_t>(w) * h * 10 > static_cast<int64_t>(has) * 11) screen::fit_size(shape, 1000, has, w, h);
}

constexpr const char* kNames[kScreenQualities] = {"auto", "saver", "low", "medium", "high", "best"};

}  // namespace

const char* screen_quality_name(ScreenQuality q) { return kNames[std::min<size_t>(static_cast<size_t>(q), kScreenQualities - 1)]; }
ScreenQuality screen_quality_from(std::string_view name) {
    for (int i = 0; i < kScreenQualities; ++i)
        if (name == kNames[i]) return static_cast<ScreenQuality>(i);
    return ScreenQuality::kAuto;
}

// ---- ScreenFeed ----

bool ScreenFeed::due(uint64_t now) const {
    std::lock_guard<std::mutex> l(lock_);
    return per_second_ > 0 && now >= next_;
}

bool ScreenFeed::size(int w, int h, int& out_w, int& out_h) const {
    std::lock_guard<std::mutex> l(lock_);
    if (per_second_ <= 0 || w < 16 || h < 16) return false;
    fit_screen(static_cast<float>(w) / static_cast<float>(h), area_, w * h, out_w, out_h);
    return true;
}

bool ScreenFeed::claim(uint64_t now) {
    std::lock_guard<std::mutex> l(lock_);
    if (per_second_ <= 0 || now < next_) return false;
    claimed_ = true;
    const uint64_t period = kSecond / static_cast<uint64_t>(per_second_);
    next_ = next_ + period > now ? next_ + period : now + period;
    return true;
}

void ScreenFeed::give(const uint8_t* px, int w, int h, int stride, uint64_t now, bool bgra, bool upside_down, float aspect) {
    if (px == nullptr || w < 16 || h < 16) return;
    std::lock_guard<std::mutex> l(lock_);
    if (per_second_ <= 0) return;
    if (!claimed_) {  // (claim() has moved it already)
        const uint64_t period = kSecond / static_cast<uint64_t>(per_second_);
        next_ = next_ + period > now ? next_ + period : now + period;  // (an even pace; after a pause, from now)
    }
    raw_.bgra = bgra;  // (put right by the coder)
    raw_.w = w, raw_.h = h, raw_.at = now;
    raw_.aspect = aspect > 0 ? aspect : static_cast<float>(w) / static_cast<float>(h);
    raw_.rgba.resize(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        const uint8_t* from = px + static_cast<ptrdiff_t>(upside_down ? h - 1 - y : y) * stride;
        uint8_t* to = raw_.rgba.data() + static_cast<size_t>(y) * w * 4;
        std::memcpy(to, from, static_cast<size_t>(w) * 4);
    }
    fresh_ = true;
    wake_.notify_all();
}

std::shared_ptr<const ScreenPicture> ScreenFeed::picture(uint8_t member) const {
    std::lock_guard<std::mutex> l(lock_);
    const auto it = pictures_.find(member);
    return it == pictures_.end() ? nullptr : it->second;
}

// ---- ScreenShare ----

ScreenShare::ScreenShare(Session& session, std::shared_ptr<ScreenFeed> feed) : session_(session), feed_(std::move(feed)) {
    relayed = [this](uint8_t member) {
        const Address a = session_.address_of(member);
        return a.family == Address::Family::kRelay && session_.endpoint().transport().last_path(a) == 0;
    };
    local = [this](uint8_t member) { return own_network(session_.address_of(member)); };
    if (session_.is_host()) {
        Guest& own = guests_.emplace_back();
        own.member = kHostMember, own.version = kVersion;
        host_version_ = kVersion;
    }
}

ScreenShare::~ScreenShare() {
    {
        std::lock_guard<std::mutex> l(feed_->lock_);
        quit_ = true;
        feed_->per_second_ = 0;
        feed_->fresh_ = false;
        feed_->pictures_.clear();
        feed_->wake_.notify_all();
    }
    {
        std::lock_guard<std::mutex> l(read_lock_);
        for (const auto& r : readings_) r->closed = true;
        read_wake_.notify_all();
    }
    if (worker_.joinable()) worker_.join();
    if (reader_.joinable()) reader_.join();
    std::lock_guard<std::mutex> l(feed_->lock_);
    feed_->pictures_.clear();
}

bool ScreenShare::available() const { return !session_.ended() && (session_.is_host() || host_has_it_); }

const ScreenShared* ScreenShare::shared_by(uint8_t member) const {
    for (const ScreenShared& s : shared_)
        if (s.member == member) return &s;
    return nullptr;
}

bool ScreenShare::watching(uint8_t member) const { return has(watches_, member); }

bool ScreenShare::coding() const {
    {
        std::lock_guard<std::mutex> l(feed_->lock_);
        if (busy_ || feed_->fresh_) return true;
    }
    std::lock_guard<std::mutex> l(read_lock_);
    return std::any_of(readings_.begin(), readings_.end(), [](const auto& r) { return r->busy || (!r->closed && !r->packets.empty()); });
}

int ScreenShare::kbps() const {
    double sum = 0;
    for (const Out& o : out_)
        if (o.cap) sum += o.rate;
    return static_cast<int>(sum);
}

ScreenFlow ScreenShare::sending() const {
    ScreenFlow f;
    for (size_t i = 0; i < kScreenLayerCount; ++i) {
        const Out& o = out_[i];
        if (o.cap == 0 || (f.quality != ScreenQuality::kAuto && o.area <= f.w * f.h)) continue;
        f.quality = quality_in(i);
        f.per_second = o.per_second, f.kbps = o.kbps, f.loss = o.loss;
        f.relayed = i == kScreenRelayed || i == kScreenSmall;
        std::lock_guard<std::mutex> l(lock_);
        f.w = orders_[i].w, f.h = orders_[i].h, f.ms = orders_[i].ms;
    }
    return f;
}

ScreenFlow ScreenShare::coming(uint8_t member) const {
    ScreenFlow f;
    const auto it = seen_.find(member);
    if (it == seen_.end() || it->second.reading == nullptr) return f;
    const Seen& s = it->second;
    f.quality = quality_in(s.layer);
    f.relayed = s.layer == kScreenRelayed || s.layer == kScreenSmall;
    f.per_second = s.per_second, f.kbps = s.kbps, f.loss = s.loss;
    std::lock_guard<std::mutex> l(read_lock_);
    f.w = s.reading->w, f.h = s.reading->h, f.ms = s.reading->ms;
    return f;
}

bool ScreenShare::small_pictures(uint8_t member) const {
    const auto it = seen_.find(member);
    return it != seen_.end() && it->second.since != 0 && (it->second.layer == kScreenSmall || it->second.layer == kScreenRelayed);
}

void ScreenShare::say(uint8_t what, uint8_t whom, bool on) {
    Say s;
    s.whom = whom, s.on = on, s.version = kVersion, s.smooth = smooth_;
    if (what == kOffer) s.quality = most_ == ScreenQuality::kAuto ? able_ : most_;
    if (what == kWatch) s.quality = taste_[whom].said = wanted(whom);
    if (session_.is_host()) return host_take(kHostMember, what, s);
    if (what != kHello && !host_has_it_) return;  // (said once the host has answered)
    const uint8_t body[5] = {what, whom, static_cast<uint8_t>(on), what == kHello ? kVersion : static_cast<uint8_t>(s.quality), static_cast<uint8_t>(s.smooth ? kSmooth : 0)};
    session_.send(kHostMember, Channel::kReliable, kSay, body, sizeof body);
}

void ScreenShare::offer(bool on) {
    if (on == offering_) return;
    offering_ = on;
    able_ = ScreenQuality::kHigh, strained_ = 0;
    if (!on) want({});  // (at once, whatever the host still says)
    say(kOffer, session_.member(), on);
}

void ScreenShare::say_offer() {
    if (offering_) say(kOffer, session_.member(), true);
}

void ScreenShare::share_as(ScreenQuality most, bool smooth) {
    if (most == most_ && smooth == smooth_) return;
    most_ = most, smooth_ = smooth;
    able_ = ScreenQuality::kHigh, strained_ = 0;
    say_offer();
}

void ScreenShare::watch_as(ScreenQuality most) {
    take_ = most;
    for (const uint8_t m : watches_) follow(m);
}

void ScreenShare::watch_as(uint8_t member, std::optional<ScreenQuality> most) {
    Taste& t = taste_[member];
    t.most = most;
    t.back = t.bad = 0, t.wait = 0;
    if (watching(member)) follow(member);
}

std::optional<ScreenQuality> ScreenShare::watched_as(uint8_t member) const {
    const auto it = taste_.find(member);
    return it == taste_.end() ? std::nullopt : it->second.most;
}

void ScreenShare::shown(uint8_t member, int rows) { taste_[member].rows = std::max(rows, 0); }

void ScreenShare::upload_limit(int kbps) { upload_kbps_ = std::max(kbps, 100); }

// what this machine wants of that member's screen: as chosen, or as large as its window shows, less what does not come through
ScreenQuality ScreenShare::wanted(uint8_t member) const {
    const auto it = taste_.find(member);
    const ScreenQuality q = it != taste_.end() && it->second.most ? *it->second.most : take_;
    if (q != ScreenQuality::kAuto) return q;
    const int rows = it == taste_.end() || it->second.rows == 0 ? 360 : it->second.rows;
    for (const ScreenQuality one : {ScreenQuality::kLow, ScreenQuality::kMedium, ScreenQuality::kHigh})
        if (rows * 4 <= layer(layer_of(one)).rows * 5) return lower(one, it == taste_.end() ? 0 : it->second.back);
    return lower(ScreenQuality::kBest, it == taste_.end() ? 0 : it->second.back);
}

// said again when it has become another one (a window being sized would ask at every step: once a second)
void ScreenShare::follow(uint8_t member) {
    Taste& t = taste_[member];
    if (!host_has_it_ && !session_.is_host()) return;
    if (wanted(member) == t.said) return;
    say(kWatch, member, true);
}

void ScreenShare::watch(uint8_t member, bool on) {
    if (on == watching(member) || member == session_.member()) return;
    if (on && watches_.size() >= kMaxWatched) return;
    if (on) watches_.push_back(member);
    else drop(member);
    say(kWatch, member, on);
}

// this machine no longer watches that member
void ScreenShare::drop(uint8_t member) {
    erase_value(watches_, member);
    seen_.erase(member);
    taste_[member].back = taste_[member].bad = 0;
    {
        std::lock_guard<std::mutex> l(read_lock_);
        for (const auto& r : readings_)
            if (r->member == member) r->closed = true, r->packets.clear();
        std::erase_if(readings_, [](const auto& r) { return r->closed && !r->busy; });
    }
    std::lock_guard<std::mutex> l(feed_->lock_);
    feed_->pictures_.erase(member);
}

// ---- the host ----

ScreenShare::Guest* ScreenShare::guest(uint8_t member) {
    for (Guest& g : guests_)
        if (g.member == member) return &g;
    return nullptr;
}

const ScreenShare::Watch* ScreenShare::Guest::watch(uint8_t whom) const {
    for (const Watch& w : watches)
        if (w.whom == whom) return &w;
    return nullptr;
}

void ScreenShare::host_take(uint8_t member, uint8_t what, const Say& s) {
    Guest* g = guest(member);
    const uint8_t whom = s.whom;
    if (what == kHello) {
        if (g == nullptr) g = &guests_.emplace_back();
        g->member = member, g->version = s.version;
        const std::vector<uint8_t> body = state_body();
        session_.send(member, Channel::kReliable, kState, body.data(), body.size());
        return;
    }
    if (g == nullptr) {
        ++stats_.refused;
        return;
    }
    if (what == kOffer) {
        if (g->offers == s.on && (!s.on || (g->most == s.quality && g->smooth == s.smooth))) return;
        if (s.on && !g->offers) {
            if (std::count_if(guests_.begin(), guests_.end(), [](const Guest& o) { return o.offers; }) >= 32) return;
            g->room = 16'384, g->notes = kNotesAtOnce, g->filled = now_;
        }
        g->offers = s.on, g->most = s.quality, g->smooth = s.smooth;
        if (!s.on)
            for (Guest& w : guests_) std::erase_if(w.watches, [&](const Watch& x) { return x.whom == member; });
    } else if (what == kWatch) {
        const Guest* from = guest(whom);
        const Watch* was = g->watch(whom);
        if (whom == member || (was == nullptr && !s.on)) return;
        if (s.on && (from == nullptr || !from->offers || (was == nullptr && g->watches.size() >= kMaxWatched))) return;
        if (was != nullptr && s.on) {
            if (was->most == s.quality) return;
            g->watches[static_cast<size_t>(was - g->watches.data())].most = s.quality;
            return host_plan();  // (who watches whom is as it was)
        }
        if (s.on) g->watches.push_back({whom, s.quality});
        else std::erase_if(g->watches, [&](const Watch& x) { return x.whom == whom; });
    } else {
        return;  // (a newer guest's)
    }
    state_changed();
    host_plan();
}

void ScreenShare::host_forget(uint8_t member) {
    const Guest* g = guest(member);
    if (g == nullptr) return;
    guests_.erase(guests_.begin() + (g - guests_.data()));
    for (Guest& w : guests_) std::erase_if(w.watches, [&](const Watch& x) { return x.whom == member; });
    state_changed();
    host_plan();
}

std::vector<uint8_t> ScreenShare::state_body() const {
    std::vector<uint8_t> body;
    Writer w(body);
    w.u8(kSharing);
    w.u8(static_cast<uint8_t>(std::count_if(guests_.begin(), guests_.end(), [](const Guest& g) { return g.offers; })));
    for (const Guest& g : guests_) {
        if (!g.offers) continue;
        std::vector<uint8_t> by;
        for (const Guest& o : guests_)
            if (o.watch(g.member) != nullptr && by.size() < 15) by.push_back(o.member);
        w.u8(g.member);
        w.u8(static_cast<uint8_t>(by.size()));
        w.bytes(by.data(), by.size());
    }
    w.u8(kVersion);
    for (const Guest& g : guests_) {
        if (!g.offers) continue;
        w.u8(static_cast<uint8_t>(g.most));
        w.u8(static_cast<uint8_t>((g.smooth ? kSmooth : 0) | (g.version >= 2 ? kChoice : 0)));
    }
    return body;
}

void ScreenShare::state_changed() {
    const std::vector<uint8_t> body = state_body();
    for (const Guest& g : guests_)
        if (g.member != kHostMember) session_.send(g.member, Channel::kReliable, kState, body.data(), body.size());
    Reader r(body.data(), body.size());
    r.u8();
    read_state(r);
}

// the layer of a screen for one that is near: the lower of what the two chose
uint8_t ScreenShare::layer_near(const Guest& from, const Guest& to, const Watch& w) const {
    if (from.version < 2) return to.version >= 2 && w.most == ScreenQuality::kSaver ? kScreenSmall : kScreenMain;
    if (to.version < 2) return from.most == ScreenQuality::kSaver ? kScreenSmall : kScreenMain;
    return layer_of(std::min(from.most, w.most));
}

// Who gets whose pictures, how large, and how much of them: again whenever somebody comes, goes or changes their mind, and now
// and then, since a way through the relay may become a direct one (or be lost)
void ScreenShare::host_plan() {
    planned_ = now_;
    routes_.clear();
    const auto far = [&](const Guest& g) { return g.member != kHostMember && relayed(g.member); };
    const auto smooth = [&](uint8_t member) {
        const Guest* g = guest(member);
        return g != nullptr && g->smooth;
    };
    int legs = 0;
    for (const Guest& g : guests_) {
        if (!g.offers) continue;
        const bool from_far = far(g);
        // one size for all that is relayed of a screen: the first version's if one of them has no other, or the least is all that is given
        bool old = g.version < 2 || g.most == ScreenQuality::kSaver, counted = false;
        for (const Guest& w : guests_)
            if (w.watch(g.member) != nullptr && (from_far || far(w)) && w.version < 2) old = true;
        std::vector<uint8_t> near;  // the layers for those near, the largest first
        for (const Guest& w : guests_) {
            const Watch* watch = w.watch(g.member);
            if (watch == nullptr) continue;
            const bool to_far = far(w);
            if (from_far || to_far) {
                const int more = (from_far && !counted ? 1 : 0) + (to_far ? 1 : 0);
                if (legs + more > static_cast<int>(kMaxRelayedLegs)) continue;  // (no room on the relay: this one waits)
                legs += more;
                counted = true;
                routes_.push_back({g.member, w.member, old ? kScreenSmall : kScreenRelayed});
            } else {
                const uint8_t l = layer_near(g, w, *watch);
                routes_.push_back({g.member, w.member, l});
                if (!has(near, l)) near.push_back(l);
            }
        }
        // no more than two codings of a screen: who asked for one between the best and the least gets the least
        if (near.size() > kMaxCodedLayers) {
            const auto less = [](uint8_t a, uint8_t b) { return kScreenLayers[a].kbps < kScreenLayers[b].kbps; };
            const uint8_t best = *std::max_element(near.begin(), near.end(), less);
            // (one that has not got the choice can only be given its own)
            const uint8_t least = has(near, kScreenMain) ? kScreenMain : *std::min_element(near.begin(), near.end(), less);
            for (Route& r : routes_)
                if (r.from == g.member && r.layer != best && r.layer != kScreenRelayed && r.layer != kScreenSmall) r.layer = least;
        }
    }
    // what the host sends over the internet: over its limit, the largest go a step down, the last ones to all of them a part each
    const auto cost = [&](const Route& r) { return most_kbps(r.layer, smooth(r.from)); };
    const auto outside = [&](const Route& r) { return r.to != kHostMember && r.layer != kScreenRelayed && r.layer != kScreenSmall && !local(r.to); };
    double part = 1;
    for (;;) {
        int sum = 0;
        Route* most = nullptr;
        for (Route& r : routes_) {
            if (!outside(r)) continue;
            sum += cost(r);
            if (r.layer >= kScreenMedium && r.layer <= kScreenBest && (most == nullptr || cost(r) > cost(*most))) most = &r;
        }
        if (sum <= upload_kbps_) break;
        if (most == nullptr) {
            part = static_cast<double>(upload_kbps_) / sum;
            break;
        }
        const uint8_t from = most->from, l = most->layer;
        for (Route& r : routes_)  // (all who have it: another coding costs the one that shares)
            if (r.from == from && r.layer == l && outside(r)) --r.layer;
    }
    for (Guest& g : guests_) {
        Want w;
        for (const Route& r : routes_) {
            if (r.from != g.member) continue;
            int kbps = cost(r);
            if (far(g) || far(*guest(r.to))) {
                kbps = std::min(kbps, kRelayKbps / std::max(legs, 1));
            } else if (outside(r)) {
                kbps = std::max(static_cast<int>(kbps * part), layer(r.layer).least);
            }
            int& asked = w.kbps[r.layer];
            asked = asked == 0 ? kbps : std::min(asked, kbps);
        }
        if (w == g.asked) continue;
        g.asked = w;
        if (g.member == kHostMember) {
            want(w);
            continue;
        }
        std::vector<uint8_t> body;
        Writer o(body);
        o.u8(kWanted);
        o.u16(static_cast<uint16_t>(w.kbps[0]));
        o.u16(static_cast<uint16_t>(w.kbps[1]));
        o.u8(static_cast<uint8_t>(kScreenLayerCount - 2));
        for (size_t i = 2; i < kScreenLayerCount; ++i) o.u16(static_cast<uint16_t>(w.kbps[i]));
        session_.send(g.member, Channel::kReliable, kState, body.data(), body.size());
    }
}

// what a member sends beyond twice what it was asked for goes no further (a relay would carry it once more, a watcher read it)
bool ScreenShare::may_pass(Guest& g, size_t bytes) {
    int asked = 0;
    for (const int k : g.asked.kbps) asked += k;
    const double most = 250.0 * asked, dt = seconds(g.filled, now_);
    g.filled = now_;
    g.room = std::min(g.room + dt * most, most / 2 + 16'384);
    g.notes = std::min(g.notes + dt * notes_a_second(asked), std::max(kNotesAtOnce, notes_a_second(asked) / 4));
    if (g.room < static_cast<double>(bytes) || g.notes < 1) {
        ++stats_.dropped;
        return false;
    }
    g.room -= static_cast<double>(bytes);
    g.notes -= 1;
    return true;
}

void ScreenShare::pass_on(uint8_t from, uint8_t layer, const std::vector<uint8_t>& body) {
    for (const Route& r : routes_) {
        if (r.from != from || r.layer != layer) continue;
        if (r.to == kHostMember) {
            take_picture(from, layer, body.data() + 2, body.size() - 2);
        } else if (session_.send(r.to, Channel::kUnreliable, kPicture, body.data(), body.size())) {
            stats_.passed_on += body.size();
        }
    }
}

// ---- the one that shares ----

void ScreenShare::want(const Want& w) {
    int per_second = 0, area = 0;
    const bool near = session_.is_host() || local(kHostMember);
    for (size_t i = 0; i < kScreenLayerCount; ++i) {
        Out& o = out_[i];
        const int cap = offering_ ? std::clamp(w.kbps[i], 0, most_kbps(i, smooth_)) : 0;
        if (cap != 0) per_second = std::max(per_second, rate_of(i, smooth_));
        if (cap != o.cap) {
            if (o.cap == 0) {
                o = Out();
                o.rate = near ? cap * 0.7 : std::min<double>(cap * 0.7, kStartKbps);
                o.filled = o.raised = o.sized = now_;
                o.area = layer(i).area;
            }
            o.cap = cap;
            o.rate = std::min<double>(o.rate, cap);
            if (cap == 0) o.queue.clear(), o.queued = 0, o.kbps = o.per_second = 0;
        }
        if (cap != 0) area = std::max(area, o.area);
        std::lock_guard<std::mutex> l(lock_);
        orders_[i].on = cap != 0;
        orders_[i].area = o.area;
        orders_[i].per_second = rate_of(i, smooth_);
        if (cap == 0) made_[i].clear();
    }
    {
        std::lock_guard<std::mutex> l(feed_->lock_);
        feed_->per_second_ = per_second;
        feed_->area_ = area;
        if (per_second == 0) feed_->fresh_ = feed_->claimed_ = false;
    }
    if (per_second != 0 && !worker_.joinable()) worker_ = std::thread([this] { work(); });
}

// the coder's own thread: a screen in, its packets out
void ScreenShare::work() {
    std::array<screen::Encoder, kScreenLayerCount> coder;
    std::array<uint64_t, kScreenLayerCount> last{};
    ScreenFeed::Raw raw;
    std::vector<uint8_t> scaled;
    screen::Planes planes;
    for (;;) {
        {
            std::unique_lock<std::mutex> l(feed_->lock_);
            busy_ = false;
            feed_->wake_.wait(l, [&] { return quit_ || feed_->fresh_; });
            if (quit_) return;
            std::swap(raw, feed_->raw_);
            feed_->fresh_ = false;
            busy_ = true;
        }
        if (raw.bgra)
            for (size_t k = 0; k + 3 < raw.rgba.size(); k += 4) std::swap(raw.rgba[k], raw.rgba[k + 2]);
        for (size_t i = 0; i < kScreenLayerCount; ++i) {
            const auto began = std::chrono::steady_clock::now();
            Order o;
            {
                std::lock_guard<std::mutex> l(lock_);
                Order& asked = orders_[i];
                if (!asked.on || asked.hold || made_[i].size() > 1) continue;
                const uint64_t period = kSecond / static_cast<uint64_t>(std::max(asked.per_second, 1));
                if (last[i] != 0 && raw.at > last[i] && raw.at - last[i] < period * 9 / 10) continue;  // (a slower one's pace)
                o = asked;
                asked.all_anew = false;
                asked.wrong.clear();
            }
            last[i] = raw.at;
            if (o.all_anew) coder[i].refresh_all();
            for (const auto& [bits, seen] : o.wrong) coder[i].refresh(bits, seen);
            int w = 0, h = 0;
            fit_screen(raw.aspect, o.area, raw.w * raw.h, w, h);
            planes.size(w, h);
            if (w == raw.w && h == raw.h) {
                screen::from_rgba(raw.rgba.data(), w * 4, planes);
            } else {
                scaled.resize(static_cast<size_t>(w) * h * 4);
                screen::scale_rgba(raw.rgba.data(), raw.w, raw.h, scaled.data(), w, h);
                screen::from_rgba(scaled.data(), w * 4, planes);
            }
            screen::Packets packets;
            coder[i].encode(planes, static_cast<uint16_t>(std::clamp(raw.aspect * 1000.0f, 250.0f, 8000.0f)), o.bytes, packets);
            const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - began).count();
            std::lock_guard<std::mutex> l(lock_);
            coded_us_ += static_cast<uint64_t>(us);
            Order& asked = orders_[i];
            asked.ms = asked.ms == 0 ? us / 1000 : asked.ms * 0.9 + us / 10000;
            asked.w = w, asked.h = h;
            if (asked.on) made_[i].push_back(std::move(packets));
        }
    }
}

void ScreenShare::send_own() {
    const bool late = !session_.is_host() && slow(kHostMember);
    const bool count = now_ - counted_ >= kSecond;
    const double since = seconds(counted_, now_);
    if (count) counted_ = now_;
    int area = 0;
    for (size_t i = 0; i < kScreenLayerCount; ++i) {
        Out& o = out_[i];
        if (o.cap == 0) continue;
        std::vector<screen::Packets> made;
        {
            std::lock_guard<std::mutex> l(lock_);
            made.swap(made_[i]);
        }
        for (screen::Packets& p : made) {
            ++stats_.pictures_sent;
            ++o.pictures;
            for (auto& packet : p) {
                packet.insert(packet.begin(), {session_.member(), static_cast<uint8_t>(i)});
                o.queued += packet.size();
                o.queue.push_back(std::move(packet));
            }
        }
        if (late && now_ - o.lowered > kSecond) lower_rate(o, i);
        if (now_ - o.raised > kSecond) {
            o.raised = now_;
            if (o.lowered == 0 || now_ - o.lowered > 3 * kSecond) o.rate = o.rate * (o.sure ? 1.08 : 1.3);
        }
        o.rate = std::min<double>(o.rate, o.cap);
        // evenly, not a whole picture at once: a home line's queue would hold the game's own messages up
        o.room = std::min(o.room + seconds(o.filled, now_) * o.rate * 125 * kPace, std::max(2.0 * screen::kPacketSize, o.rate * 125 * kPace / 30));
        o.filled = now_;
        while (!o.queue.empty() && o.room > 0) {
            const std::vector<uint8_t>& body = o.queue.front();
            o.room -= static_cast<double>(body.size()) + kOverhead;
            stats_.bytes_sent += body.size();
            o.bytes += body.size();
            if (session_.is_host()) pass_on(kHostMember, static_cast<uint8_t>(i), body);
            else session_.send(kHostMember, Channel::kUnreliable, kPicture, body.data(), body.size());
            o.queued -= body.size();
            o.queue.pop_front();
        }
        if (count) {
            o.kbps = static_cast<int>(static_cast<double>(o.bytes) / 125 / std::max(since, 0.001));
            o.per_second = static_cast<int>(static_cast<double>(o.pictures) / std::max(since, 0.001) + 0.5);
            o.bytes = o.pictures = 0;
        }
        const int per_second = rate_of(i, smooth_);
        // a rate too low for the size: a smaller picture, sharper than a coarse one. Each change begins anew, so not often
        if (i > kScreenSmall) {
            const double fits = o.rate * 1000 / (per_second * kBits * std::pow(30.0 / per_second, 0.7));
            const int most = layer(i).area, least = std::min(most, kScreenLayers[kScreenSmall].area);
            const int next = static_cast<int>(std::clamp(fits, static_cast<double>(least), static_cast<double>(most)));
            if ((next < o.area * 7 / 10 && now_ - o.sized > kSecond) || ((next > o.area * 14 / 10 || (next == most && next > o.area * 11 / 10)) && now_ - o.sized > 4 * kSecond))
                o.area = next, o.sized = now_;
        }
        area = std::max(area, o.area);
        const double picture = o.rate * 125 / per_second;
        const double packets = std::ceil(picture / screen::kPacketSize);
        std::lock_guard<std::mutex> l(lock_);
        orders_[i].area = o.area;
        orders_[i].bytes = static_cast<size_t>(std::max(picture - packets * kOverhead, 200.0));
        orders_[i].hold = static_cast<double>(o.queued) > picture / 2;
    }
    if (area != 0) {
        std::lock_guard<std::mutex> l(feed_->lock_);
        feed_->area_ = area;
    }
}

void ScreenShare::lower_rate(Out& o, size_t i) {
    o.rate = std::max<double>(o.rate * 0.7, layer(i).least);
    o.lowered = now_;
    o.sure = true;
}

// kAuto's: a processor that spends most of a core on coding this machine's screen gives a smaller one
void ScreenShare::judge_coder() {
    if (now_ - judged_ < kSecond) return;
    const double dt = seconds(judged_, now_);
    judged_ = now_;
    uint64_t worked = 0;
    {
        std::lock_guard<std::mutex> l(lock_);
        std::swap(worked, coded_us_);
    }
    if (!offering_ || most_ != ScreenQuality::kAuto || dt <= 0) return;
    strained_ = static_cast<double>(worked) / 1e6 > dt * 0.6 ? strained_ + 1 : 0;
    if (strained_ < 3 || able_ <= ScreenQuality::kLow) return;
    strained_ = 0;
    able_ = lower(able_, 1);
    say_offer();
}

void ScreenShare::take_report(Reader& r, uint8_t layer) {
    const uint8_t flags = r.u8(), loss = r.u8();
    const uint16_t seen = r.u16();
    std::vector<uint8_t> bits(layer > kScreenSmall ? r.u16() : r.u8());
    if (layer >= kScreenLayerCount || !r.ok() || r.left() < bits.size()) {
        ++stats_.refused;
        return;
    }
    for (uint8_t& b : bits) b = r.u8();
    Out& o = out_[layer];
    if (o.cap == 0) return;
    o.loss = loss;
    if (loss > 4) o.raised = now_;  // (a few lost are the line's own; it goes no faster meanwhile)
    if ((loss > 10 || (flags & kSlow)) && now_ - o.lowered > kSecond) lower_rate(o, layer);
    const bool all = (flags & kAll) != 0 && (o.renewed == 0 || now_ - o.renewed > kSecond / 2);
    if (all) o.renewed = now_;
    std::lock_guard<std::mutex> l(lock_);
    orders_[layer].all_anew = orders_[layer].all_anew || all;
    if (!bits.empty() && orders_[layer].wrong.size() < 8) orders_[layer].wrong.emplace_back(std::move(bits), seen);
}

// ---- the one that watches ----

std::shared_ptr<ScreenShare::Reading> ScreenShare::read_anew(uint8_t member) {
    auto r = std::make_shared<Reading>();
    r->member = member;
    {
        std::lock_guard<std::mutex> l(read_lock_);
        for (const auto& o : readings_)
            if (o->member == member) o->closed = true, o->packets.clear();
        std::erase_if(readings_, [](const auto& o) { return o->closed && !o->busy; });
        readings_.push_back(r);
    }
    if (!reader_.joinable()) reader_ = std::thread([this] { read(); });
    return r;
}

void ScreenShare::take_picture(uint8_t from, uint8_t layer, const uint8_t* packet, size_t size) {
    if (!watching(from) || layer >= kScreenLayerCount) return;
    Seen& s = seen_[from];
    if (s.layer != layer || s.since == 0) {
        if (s.since != 0 && now_ - s.since < kSecond / 2) return;  // (the last of the other size, still on their way)
        s.reading = read_anew(from);
        s.layer = layer;
        s.since = s.shown = now_;
        s.lost = s.received = s.pictures = s.pictures_seen = 0;
        s.newest = -1;
    }
    // (twice what is sent, since they come unevenly; whoever shares may have chosen the smooth one)
    const ScreenLayer& l = kScreenLayers[layer];
    const double shows = std::max(30, rate_of(layer, true) * (l.smooth ? 3 : 4) / 2), notes = notes_a_second(most_kbps(layer, true));
    s.notes = std::min(s.notes + seconds(s.filled, now_) * notes, std::max(kNotesAtOnce, notes / 4));
    s.shows = std::min(s.shows + seconds(s.filled, now_) * shows, kShownAtOnce);
    s.filled = now_;
    if (s.notes < 1) return;
    s.notes -= 1;
    if (screen::PacketHeader h; screen::read_header(packet, size, h)) {
        if (h.bw * h.bh * screen::kBlock * screen::kBlock > std::max(200'000, l.area * 5 / 4)) {
            ++stats_.refused;
            return;
        }
        const uint16_t ahead = static_cast<uint16_t>(h.frame - s.newest);
        if (s.newest < 0 || (ahead != 0 && ahead < 0x8000)) {  // a picture begins: each is rebuilt whole, however little it brings
            if (s.shows < 1) return;
            s.shows -= 1;
            s.newest = h.frame;
        }
    }
    s.bytes += size;
    std::lock_guard<std::mutex> lock(read_lock_);
    Reading& r = *s.reading;
    if (r.pictures != s.pictures_seen) {
        s.pictures_seen = r.pictures;
        s.shown = now_;
    } else if (now_ - s.shown > 3 * kSecond) {
        s.since = 0;  // (packets and no picture: its numbers began again)
        return;
    }
    if (r.packets.size() >= kMostWaiting) return;
    r.packets.emplace_back(packet, packet + size);
    read_wake_.notify_all();
}

// the reader's own thread: the members' packets in, their pictures out
void ScreenShare::read() {
    std::deque<std::vector<uint8_t>> packets;
    std::unique_lock<std::mutex> l(read_lock_);
    for (;;) {
        std::shared_ptr<Reading> r;
        read_wake_.wait(l, [&] {
            if (quit_) return true;
            for (const auto& one : readings_)
                if (!one->closed && !one->packets.empty()) return r = one, true;
            return false;
        });
        if (quit_) return;
        r->busy = true;
        packets.swap(r->packets);
        std::rotate(readings_.begin(), std::find(readings_.begin(), readings_.end(), r) + 1, readings_.end());  // (each in turn)
        l.unlock();
        const auto began = std::chrono::steady_clock::now();
        int pictures = 0;
        for (const auto& p : packets) {
            if (r->closed) break;
            if (!r->decoder.packet(p.data(), p.size())) continue;
            ++pictures;
            const screen::Planes& in = r->decoder.picture();
            auto shown = std::make_shared<ScreenPicture>();
            shown->w = in.w, shown->h = in.h;
            shown->aspect = static_cast<float>(r->decoder.aspect()) / 1000.0f;
            shown->at = clock_;
            shown->rgba.resize(static_cast<size_t>(in.w) * in.h * 4);
            screen::to_rgba(in, shown->rgba.data(), in.w * 4);
            std::lock_guard<std::mutex> f(feed_->lock_);
            if (r->closed) break;  // (drop() closes it before it takes the picture away)
            shown->number = ++feed_->numbers_;
            feed_->pictures_[r->member] = std::move(shown);
        }
        packets.clear();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
        int wrong = 0;
        std::vector<uint8_t> bits = r->decoder.damage(&wrong);
        l.lock();
        r->busy = false;
        r->any = r->decoder.any();
        r->frame = r->decoder.frame();
        r->bits = std::move(bits), r->wrong = wrong;
        r->lost = r->decoder.lost(), r->received = r->decoder.received();
        r->pictures += static_cast<uint64_t>(pictures);
        r->w = r->decoder.picture().w, r->h = r->decoder.picture().h;
        if (pictures > 0) r->ms = r->ms == 0 ? ms / pictures : r->ms * 0.9 + ms / pictures * 0.1;
    }
}

// what a watcher has to say to the one it watches: at once a second when all is well, four times when it is not
void ScreenShare::tell(uint8_t whom, Seen& s) {
    bool any = false;
    int wrong = 0;
    uint16_t frame = 0;
    uint64_t lost = 0, received = 0, pictures = 0;
    std::vector<uint8_t> bits;
    double ms = 0;
    if (s.since != 0 && s.reading != nullptr) {
        std::lock_guard<std::mutex> l(read_lock_);
        const Reading& r = *s.reading;
        any = r.any, wrong = r.wrong, frame = r.frame, lost = r.lost, received = r.received, pictures = r.pictures, ms = r.ms;
        if (wrong != 0) bits = r.bits;
    }
    if (!any && now_ - s.told < kSecond / 2) return;
    if (now_ - s.told < (wrong != 0 || !any ? kSecond / 5 : kSecond)) return;
    s.told = now_;
    if (now_ - s.counted >= kSecond) {
        const double since = std::max(seconds(s.counted, now_), 0.001);
        const uint64_t gone = lost - s.lost, came = received - s.received;
        s.loss = static_cast<uint8_t>(gone + came == 0 ? 0 : gone * 100 / (gone + came));
        s.per_second = static_cast<int>(static_cast<double>(pictures - s.pictures) / since + 0.5);
        s.kbps = static_cast<int>(static_cast<double>(s.bytes) / 125 / since);
        s.lost = lost, s.received = received, s.pictures = pictures, s.bytes = 0;
        s.counted = now_;
        // kAuto: a line that goes on losing, or a processor that spends its time here, gets less; and tries again later, each time later
        Taste& t = taste_[whom];
        const bool bad = s.loss > 10 || ms * s.per_second > 500;
        t.bad = bad ? t.bad + 1 : 0;
        if (t.bad >= 4 && t.back < 3) {
            ++t.back;
            t.bad = 0;
            // (what fails again right after it was tried waits twice as long)
            t.wait = t.tried && now_ - t.changed < 30 * kSecond ? std::min(t.wait * 2, 240 * kSecond) : 15 * kSecond;
            t.tried = false;
            t.changed = now_;
        } else if (!bad && t.back > 0 && now_ - t.changed > t.wait) {
            --t.back;
            t.tried = true;
            t.changed = now_;
        }
        follow(whom);
    }
    if (whom == kHostMember && session_.is_host()) return;
    const bool all = !any;
    const bool some = !all && wrong != 0 && bits.size() < (s.layer > kScreenSmall ? 600u : 256u);
    std::vector<uint8_t> body;
    Writer w(body);
    w.u8(whom);
    w.u8(s.layer);
    w.u8(static_cast<uint8_t>((all ? kAll : 0) | (!session_.is_host() && slow(kHostMember) ? kSlow : 0)));
    w.u8(s.loss);
    w.u16(frame);
    if (s.layer > kScreenSmall) w.u16(static_cast<uint16_t>(some ? bits.size() : 0));
    else w.u8(static_cast<uint8_t>(some ? bits.size() : 0));
    if (some) w.bytes(bits.data(), bits.size());
    session_.send(session_.is_host() ? whom : kHostMember, Channel::kUnreliable, kReport, body.data(), body.size());
}

// the round trip to that member has grown well past its best: its line's queue is filling
bool ScreenShare::slow(uint8_t member) {
    const uint64_t rtt = session_.rtt_us(member);
    if (rtt == 0) return false;
    uint64_t& best = best_rtt_[member];
    if (best == 0 || rtt < best) best = rtt;
    else best += (rtt - best) / 2048;  // (a way that has become longer is the normal one after a while)
    return rtt > best + best / 2 + 60'000;
}

bool ScreenShare::read_state(Reader& r) {
    std::vector<ScreenShared> now;
    for (int n = r.u8(); n > 0 && r.ok(); --n) {
        ScreenShared s;
        s.member = r.u8();
        s.watchers.resize(r.u8());
        for (uint8_t& w : s.watchers) w = r.u8();
        now.push_back(std::move(s));
    }
    if (!r.ok()) return false;
    if (r.left() > 0) {
        host_version_ = std::max<uint8_t>(r.u8(), 1);
        for (ScreenShared& s : now) {
            s.most = quality_of(r.u8());
            const uint8_t flags = r.u8();
            s.smooth = (flags & kSmooth) != 0;
            s.adjustable = (flags & kChoice) != 0;
        }
        if (!r.ok()) return false;
    }
    shared_ = std::move(now);
    // one that stopped is no longer watched: should they share again, they are asked for again
    for (const uint8_t m : std::vector<uint8_t>(watches_))
        if (shared_by(m) == nullptr) drop(m);
    return true;
}

// ---- the session's side ----

bool ScreenShare::on_event(const SessionEvent& e) {
    if (e.kind == SessionEvent::Kind::kMemberLeft) {
        taste_.erase(e.member);  // (the number may be another player's next)
        if (session_.is_host()) host_forget(e.member);
    }
    if (e.kind == SessionEvent::Kind::kEnded) {
        offering_ = false;
        want({});
        shared_.clear();
        for (const uint8_t m : std::vector<uint8_t>(watches_)) drop(m);
    }
    if (e.kind != SessionEvent::Kind::kMessage || e.type < kFirstScreenMessageType || e.type > kLastScreenMessageType) return false;
    Reader r(e.data.data(), e.data.size());
    const bool host = session_.is_host();
    if (!host && e.member != kHostMember) {
        ++stats_.refused;
        return true;
    }
    if (host && e.type == kSay) {
        const uint8_t what = r.u8();
        Say s;
        s.whom = r.u8(), s.on = r.u8() != 0;
        if (r.ok() && r.left() > 0) {
            const uint8_t word = r.u8();
            if (what == kHello) s.version = std::max<uint8_t>(word, 1);
            else s.quality = quality_of(word);
            if (r.left() > 0) s.smooth = (r.u8() & kSmooth) != 0;
        }
        if (r.ok()) host_take(e.member, what, s);
        else ++stats_.refused;
    } else if (!host && e.type == kState) {
        const uint8_t what = r.u8();
        if (what == kSharing) {
            if (!read_state(r)) ++stats_.refused;
            if (!host_has_it_) {
                host_has_it_ = true;
                if (offering_) say(kOffer, session_.member(), true);
            }
        } else if (what == kWanted) {
            Want w;
            w.kbps[0] = r.u16(), w.kbps[1] = r.u16();
            if (r.ok() && r.left() > 0)
                for (size_t n = r.u8(), i = 2; n > 0 && r.ok(); --n, ++i) {
                    const int kbps = r.u16();
                    if (i < kScreenLayerCount) w.kbps[i] = kbps;
                }
            if (r.ok()) want(w);
            else ++stats_.refused;
        }
    } else if (e.type == kPicture && e.data.size() >= 2 + screen::kHeaderSize && e.data.size() <= 2 + screen::kPacketSize) {
        const uint8_t from = e.data[0], layer = e.data[1];
        if (!host) {
            take_picture(from, layer, e.data.data() + 2, e.data.size() - 2);
            return true;
        }
        Guest* g = guest(e.member);
        if (g == nullptr || from != e.member || layer >= kScreenLayerCount || !g->offers) ++stats_.refused;
        else if (g->asked.kbps[layer] != 0 && may_pass(*g, e.data.size())) pass_on(from, layer, e.data);
    } else if (e.type == kReport) {
        const uint8_t whom = r.u8(), layer = r.u8();
        if (!host || whom == kHostMember) {
            if (r.ok() && whom == session_.member()) take_report(r, layer);
            else ++stats_.refused;
            return true;
        }
        Guest* g = guest(e.member);
        if (g == nullptr || !r.ok() || e.data.size() > 640 || g->watch(whom) == nullptr) {
            ++stats_.refused;
            return true;
        }
        session_.send(whom, Channel::kUnreliable, kReport, e.data.data(), e.data.size());
    } else {
        ++stats_.refused;
    }
    return true;
}

void ScreenShare::update(uint64_t now_us) {
    now_ = clock_ = now_us;
    if (session_.ended() || session_.member() == kNoMember) return;
    if (!session_.is_host() && !said_hello_) {
        said_hello_ = true;
        say(kHello, 0, true);  // (a host without the share takes no notice)
    }
    if (session_.is_host() && now_ - planned_ > kSecond) host_plan();
    send_own();
    judge_coder();
    for (const uint8_t m : watches_) tell(m, seen_[m]);
}

}  // namespace rac::net
