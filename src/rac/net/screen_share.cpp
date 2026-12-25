// rac::net's ScreenShare (screen_share.h): message types 36 .. 39 on the Session.
#include "screen_share.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rac::net {

namespace {

// (a message may grow: a reader takes what it knows and leaves the rest)
enum : uint32_t {
    kSay = 36,      // guest -> host, reliable: u8 what (kHello, kOffer, kWatch), u8 whom, u8 on
    kState = 37,    // host -> guest, reliable: u8 what: kSharing: u8 n, n x (u8 member, u8 watchers, u8 each);
                    //   kWanted, to one that shares: u16 kbit/s of each layer, 0: not wanted
    kPicture = 38,  // the one that shares -> host -> watchers, unreliable: u8 member, u8 layer, a packet of screen/codec.h
    kReport = 39,   // watcher -> host -> the one that shares, unreliable: u8 member, u8 layer, u8 flags (kAll, kSlow), u8 packets
                    //   lost of 100, u16 the last picture, u8 n, n bytes: its blocks that are not right
};
enum : uint8_t { kHello = 1, kOffer = 2, kWatch = 3 };
enum : uint8_t { kSharing = 1, kWanted = 2 };
enum : uint8_t { kAll = 1, kSlow = 2 };

constexpr double kOverhead = 44;             // a message's own bytes, the packet's and UDP's, about
constexpr double kPace = 1.4;                // how much faster than the rate a picture leaves
constexpr double kNotesASecond = 220, kNotesAtOnce = 120;  // messages of one screen
constexpr double kShownASecond = 30, kShownAtOnce = 8;     // pictures of one screen rebuilt (twice what is sent: they come unevenly)
constexpr int kLargestShown = 200'000;                     // pixels, well over the main layer's
constexpr int kLeast[2] = {90, 40};          // kbit/s: a rate goes no lower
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

}  // namespace

// ---- ScreenFeed ----

bool ScreenFeed::due(uint64_t now) const {
    std::lock_guard<std::mutex> l(lock_);
    return per_second_ > 0 && now >= next_;
}

void ScreenFeed::give(const uint8_t* px, int w, int h, int stride, uint64_t now, bool bgra, bool upside_down, float aspect) {
    if (px == nullptr || w < 16 || h < 16) return;
    std::lock_guard<std::mutex> l(lock_);
    if (per_second_ <= 0) return;
    const uint64_t period = kSecond / static_cast<uint64_t>(per_second_);
    next_ = next_ + period > now ? next_ + period : now + period;  // (an even pace; after a pause, from now)
    raw_.w = w, raw_.h = h, raw_.at = now;
    raw_.aspect = aspect > 0 ? aspect : static_cast<float>(w) / static_cast<float>(h);
    raw_.rgba.resize(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        const uint8_t* from = px + static_cast<ptrdiff_t>(upside_down ? h - 1 - y : y) * stride;
        uint8_t* to = raw_.rgba.data() + static_cast<size_t>(y) * w * 4;
        std::memcpy(to, from, static_cast<size_t>(w) * 4);
        if (bgra)
            for (int x = 0; x < w; ++x) std::swap(to[x * 4], to[x * 4 + 2]);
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
    if (session_.is_host()) guests_.emplace_back().member = kHostMember;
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
    if (worker_.joinable()) worker_.join();
}

bool ScreenShare::available() const { return !session_.ended() && (session_.is_host() || host_has_it_); }

const ScreenShared* ScreenShare::shared_by(uint8_t member) const {
    for (const ScreenShared& s : shared_)
        if (s.member == member) return &s;
    return nullptr;
}

bool ScreenShare::watching(uint8_t member) const { return has(watches_, member); }

bool ScreenShare::coding() const {
    std::lock_guard<std::mutex> l(feed_->lock_);
    return busy_ || feed_->fresh_;
}

int ScreenShare::kbps() const { return static_cast<int>((out_[0].cap ? out_[0].rate : 0) + (out_[1].cap ? out_[1].rate : 0)); }

bool ScreenShare::small_pictures(uint8_t member) const {
    const auto it = seen_.find(member);
    return it != seen_.end() && it->second.layer == kScreenSmall;
}

void ScreenShare::say(uint8_t what, uint8_t whom, bool on) {
    if (session_.is_host()) return host_take(kHostMember, what, whom, on);
    if (what != kHello && !host_has_it_) return;  // (said once the host has answered)
    const uint8_t body[3] = {what, whom, static_cast<uint8_t>(on)};
    session_.send(kHostMember, Channel::kReliable, kSay, body, sizeof body);
}

void ScreenShare::offer(bool on) {
    if (on == offering_) return;
    offering_ = on;
    if (!on) want({});  // (at once, whatever the host still says)
    say(kOffer, session_.member(), on);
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
    std::lock_guard<std::mutex> l(feed_->lock_);
    feed_->pictures_.erase(member);
}

// ---- the host ----

ScreenShare::Guest* ScreenShare::guest(uint8_t member) {
    for (Guest& g : guests_)
        if (g.member == member) return &g;
    return nullptr;
}

void ScreenShare::host_take(uint8_t member, uint8_t what, uint8_t whom, bool on) {
    Guest* g = guest(member);
    if (what == kHello) {
        if (g == nullptr) guests_.emplace_back().member = member;
        const std::vector<uint8_t> body = state_body();
        session_.send(member, Channel::kReliable, kState, body.data(), body.size());
        return;
    }
    if (g == nullptr) {
        ++stats_.refused;
        return;
    }
    if (what == kOffer) {
        if (g->offers == on || (on && std::count_if(guests_.begin(), guests_.end(), [](const Guest& o) { return o.offers; }) >= 32)) return;
        g->offers = on;
        g->room = 16'384, g->notes = kNotesAtOnce, g->filled = now_;
        if (!on)
            for (Guest& w : guests_) erase_value(w.watches, member);
    } else if (what == kWatch) {
        const Guest* s = guest(whom);
        if (has(g->watches, whom) == on || whom == member) return;
        if (on && (s == nullptr || !s->offers || g->watches.size() >= kMaxWatched)) return;
        if (on) g->watches.push_back(whom);
        else erase_value(g->watches, whom);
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
    for (Guest& w : guests_) erase_value(w.watches, member);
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
            if (has(o.watches, g.member) && by.size() < 15) by.push_back(o.member);
        w.u8(g.member);
        w.u8(static_cast<uint8_t>(by.size()));
        w.bytes(by.data(), by.size());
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

// Who gets whose pictures, how large, and how much of them: again whenever somebody comes, goes or changes their mind, and now
// and then, since a way through the relay may become a direct one (or be lost)
void ScreenShare::host_plan() {
    planned_ = now_;
    routes_.clear();
    int legs = 0, sent = 0;
    for (const Guest& g : guests_) {
        if (!g.offers) continue;
        const bool far = g.member != kHostMember && relayed(g.member);
        bool counted = false;
        for (const Guest& w : guests_) {
            if (!has(w.watches, g.member)) continue;
            const bool far_too = w.member != kHostMember && relayed(w.member);
            const int more = (far && !counted ? 1 : 0) + (far_too ? 1 : 0);
            if (legs + more > static_cast<int>(kMaxRelayedLegs)) continue;  // (no room on the relay: this one waits)
            legs += more;
            counted = true;
            routes_.push_back({g.member, w.member, far || far_too ? kScreenSmall : kScreenMain});
            if (!far && !far_too && w.member != kHostMember) ++sent;
        }
    }
    const int small = std::min(kScreenLayers[kScreenSmall].kbps, kRelayKbps / std::max(legs, 1));
    const int main = std::min(kScreenLayers[kScreenMain].kbps, std::max(kHostUploadKbps / std::max(sent, 1), kLeast[0]));
    for (Guest& g : guests_) {
        Want w;
        for (const Route& r : routes_)
            if (r.from == g.member) w.kbps[r.layer] = r.layer == kScreenSmall ? small : main;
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
        session_.send(g.member, Channel::kReliable, kState, body.data(), body.size());
    }
}

// what a member sends beyond twice what it was asked for goes no further (a relay would carry it once more, a watcher read it)
bool ScreenShare::may_pass(Guest& g, size_t bytes) {
    const double most = 250.0 * (g.asked.kbps[0] + g.asked.kbps[1]), dt = seconds(g.filled, now_);
    g.filled = now_;
    g.room = std::min(g.room + dt * most, most / 2 + 16'384);
    g.notes = std::min(g.notes + dt * kNotesASecond, kNotesAtOnce);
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
    for (size_t i = 0; i < 2; ++i) {
        Out& o = out_[i];
        const int cap = offering_ ? std::clamp(w.kbps[i], 0, kScreenLayers[i].kbps) : 0;
        if (cap == o.cap) continue;
        if (o.cap == 0) o.rate = cap * 0.7, o.filled = o.raised = now_;
        o.cap = cap;
        o.rate = std::min<double>(o.rate, cap);
        if (cap == 0) o.queue.clear(), o.queued = 0;
        std::lock_guard<std::mutex> l(lock_);
        orders_[i].on = cap != 0;
        if (cap == 0) made_[i].clear();
    }
    const int per_second = out_[0].cap ? kScreenLayers[0].per_second : out_[1].cap ? kScreenLayers[1].per_second : 0;
    {
        std::lock_guard<std::mutex> l(feed_->lock_);
        feed_->per_second_ = per_second;
        if (per_second == 0) feed_->fresh_ = false;
    }
    if (per_second != 0 && !worker_.joinable()) worker_ = std::thread([this] { work(); });
}

// the coder's own thread: a screen in, its packets out
void ScreenShare::work() {
    std::array<screen::Encoder, 2> coder;
    std::array<uint64_t, 2> last{};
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
        for (size_t i = 0; i < 2; ++i) {
            const uint64_t period = kSecond / static_cast<uint64_t>(kScreenLayers[i].per_second);
            if (last[i] != 0 && raw.at > last[i] && raw.at - last[i] < period * 9 / 10) continue;  // (the small one's slower pace)
            Order o;
            {
                std::lock_guard<std::mutex> l(lock_);
                if (!orders_[i].on || orders_[i].hold || made_[i].size() > 1) continue;
                o = std::move(orders_[i]);
                orders_[i].on = true, orders_[i].hold = false, orders_[i].bytes = o.bytes, orders_[i].all_anew = false;
                orders_[i].wrong.clear();
            }
            last[i] = raw.at;
            if (o.all_anew) coder[i].refresh_all();
            for (const auto& [bits, seen] : o.wrong) coder[i].refresh(bits, seen);
            int w = 0, h = 0;
            // (never a larger picture than the screen itself)
            screen::fit_size(static_cast<int>(raw.aspect * 1000), 1000, std::min(kScreenLayers[i].area, raw.w * raw.h), w, h);
            scaled.resize(static_cast<size_t>(w) * h * 4);
            screen::scale_rgba(raw.rgba.data(), raw.w, raw.h, scaled.data(), w, h);
            planes.size(w, h);
            screen::from_rgba(scaled.data(), w * 4, planes);
            screen::Packets packets;
            coder[i].encode(planes, static_cast<uint16_t>(std::clamp(raw.aspect * 1000.0f, 250.0f, 8000.0f)), o.bytes, packets);
            std::lock_guard<std::mutex> l(lock_);
            if (orders_[i].on) made_[i].push_back(std::move(packets));
        }
    }
}

void ScreenShare::send_own() {
    const bool late = !session_.is_host() && slow(kHostMember);
    for (size_t i = 0; i < 2; ++i) {
        Out& o = out_[i];
        if (o.cap == 0) continue;
        std::vector<screen::Packets> made;
        {
            std::lock_guard<std::mutex> l(lock_);
            made.swap(made_[i]);
        }
        for (screen::Packets& p : made) {
            ++stats_.pictures_sent;
            for (auto& packet : p) {
                packet.insert(packet.begin(), {session_.member(), static_cast<uint8_t>(i)});
                o.queued += packet.size();
                o.queue.push_back(std::move(packet));
            }
        }
        if (late && now_ - o.lowered > kSecond) o.rate = std::max<double>(o.rate * 0.7, kLeast[i]), o.lowered = now_;
        if (now_ - o.raised > kSecond) {
            o.raised = now_;
            if (now_ - o.lowered > 3 * kSecond) o.rate = o.rate * 1.08;
        }
        o.rate = std::min<double>(o.rate, o.cap);
        // evenly, not a whole picture at once: a home line's queue would hold the game's own messages up
        o.room = std::min(o.room + seconds(o.filled, now_) * o.rate * 125 * kPace, 2.0 * screen::kPacketSize);
        o.filled = now_;
        while (!o.queue.empty() && o.room > 0) {
            const std::vector<uint8_t>& body = o.queue.front();
            o.room -= static_cast<double>(body.size()) + kOverhead;
            stats_.bytes_sent += body.size();
            if (session_.is_host()) pass_on(kHostMember, static_cast<uint8_t>(i), body);
            else session_.send(kHostMember, Channel::kUnreliable, kPicture, body.data(), body.size());
            o.queued -= body.size();
            o.queue.pop_front();
        }
        const double picture = o.rate * 125 / kScreenLayers[i].per_second;
        const double packets = std::ceil(picture / screen::kPacketSize);
        std::lock_guard<std::mutex> l(lock_);
        orders_[i].bytes = static_cast<size_t>(std::max(picture - packets * kOverhead, 200.0));
        orders_[i].hold = static_cast<double>(o.queued) > picture / 2;
    }
}

void ScreenShare::take_report(Reader& r, uint8_t layer) {
    const uint8_t flags = r.u8(), loss = r.u8();
    const uint16_t seen = r.u16();
    std::vector<uint8_t> bits(r.u8());
    if (layer > 1 || !r.ok() || r.left() < bits.size()) {
        ++stats_.refused;
        return;
    }
    for (uint8_t& b : bits) b = r.u8();
    Out& o = out_[layer];
    if (o.cap == 0) return;
    if (loss > 4) o.raised = now_;  // (a few lost are the line's own; it goes no faster meanwhile)
    if ((loss > 10 || (flags & kSlow)) && now_ - o.lowered > kSecond) o.rate = std::max<double>(o.rate * 0.7, kLeast[layer]), o.lowered = now_;
    const bool all = (flags & kAll) != 0 && (o.renewed == 0 || now_ - o.renewed > kSecond / 2);
    if (all) o.renewed = now_;
    std::lock_guard<std::mutex> l(lock_);
    orders_[layer].all_anew = orders_[layer].all_anew || all;
    if (!bits.empty() && orders_[layer].wrong.size() < 8) orders_[layer].wrong.emplace_back(std::move(bits), seen);
}

// ---- the one that watches ----

void ScreenShare::take_picture(uint8_t from, uint8_t layer, const uint8_t* packet, size_t size) {
    if (!watching(from) || layer > 1) return;
    Seen& s = seen_[from];
    if (s.layer != layer || s.since == 0) {
        if (s.since != 0 && now_ - s.since < kSecond / 2) return;  // (the last of the other size, still on their way)
        s.decoder = screen::Decoder();
        s.layer = layer;
        s.since = s.shown = now_;
        s.lost = s.received = 0;
        s.newest = -1;
    }
    s.notes = std::min(s.notes + seconds(s.filled, now_) * kNotesASecond, kNotesAtOnce);
    s.pictures = std::min(s.pictures + seconds(s.filled, now_) * kShownASecond, kShownAtOnce);
    s.filled = now_;
    if (s.notes < 1) return;
    s.notes -= 1;
    if (screen::PacketHeader h; screen::read_header(packet, size, h)) {
        if (h.bw * h.bh * screen::kBlock * screen::kBlock > kLargestShown) {
            ++stats_.refused;
            return;
        }
        const uint16_t ahead = static_cast<uint16_t>(h.frame - s.newest);
        if (s.newest < 0 || (ahead != 0 && ahead < 0x8000)) {  // a picture begins: each is rebuilt whole, however little it brings
            if (s.pictures < 1) return;
            s.pictures -= 1;
            s.newest = h.frame;
        }
    }
    if (!s.decoder.packet(packet, size)) {
        if (now_ - s.shown > 3 * kSecond) s.since = 0;  // (packets and no picture: its numbers began again)
        return;
    }
    s.shown = now_;
    const screen::Planes& p = s.decoder.picture();
    auto shown = std::make_shared<ScreenPicture>();
    shown->w = p.w, shown->h = p.h;
    shown->aspect = static_cast<float>(s.decoder.aspect()) / 1000.0f;
    shown->at = now_;
    shown->rgba.resize(static_cast<size_t>(p.w) * p.h * 4);
    screen::to_rgba(p, shown->rgba.data(), p.w * 4);
    std::lock_guard<std::mutex> l(feed_->lock_);
    shown->number = ++feed_->numbers_;
    feed_->pictures_[from] = std::move(shown);
}

// what a watcher has to say to the one it watches: at once a second when all is well, four times when it is not
void ScreenShare::tell(uint8_t whom, Seen& s) {
    if (s.since == 0 || !s.decoder.any()) {
        if (now_ - s.told < kSecond / 2) return;
    }
    int wrong = 0;
    const std::vector<uint8_t>& bits = s.decoder.damage(&wrong);
    if (now_ - s.told < (wrong != 0 || !s.decoder.any() ? kSecond / 5 : kSecond)) return;
    s.told = now_;
    if (now_ - s.counted >= kSecond) {
        const uint64_t lost = s.decoder.lost() - s.lost, came = s.decoder.received() - s.received;
        s.loss = static_cast<uint8_t>(lost + came == 0 ? 0 : lost * 100 / (lost + came));
        s.lost = s.decoder.lost(), s.received = s.decoder.received();
        s.counted = now_;
    }
    const bool all = !s.decoder.any();
    const bool some = !all && wrong != 0 && bits.size() < 256;
    std::vector<uint8_t> body;
    Writer w(body);
    w.u8(whom);
    w.u8(s.layer);
    w.u8(static_cast<uint8_t>((all ? kAll : 0) | (!session_.is_host() && slow(kHostMember) ? kSlow : 0)));
    w.u8(s.loss);
    w.u16(s.decoder.frame());
    w.u8(static_cast<uint8_t>(some ? bits.size() : 0));
    if (some) w.bytes(bits.data(), bits.size());
    if (whom == kHostMember && session_.is_host()) return;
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
    shared_ = std::move(now);
    // one that stopped is no longer watched: should they share again, they are asked for again
    for (const uint8_t m : std::vector<uint8_t>(watches_))
        if (shared_by(m) == nullptr) drop(m);
    return true;
}

// ---- the session's side ----

bool ScreenShare::on_event(const SessionEvent& e) {
    if (e.kind == SessionEvent::Kind::kMemberLeft && session_.is_host()) host_forget(e.member);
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
        const uint8_t what = r.u8(), whom = r.u8(), on = r.u8();
        if (r.ok()) host_take(e.member, what, whom, on != 0);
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
        if (g == nullptr || from != e.member || layer > 1 || !g->offers) ++stats_.refused;
        else if (g->asked.kbps[layer] != 0 && may_pass(*g, e.data.size())) pass_on(from, layer, e.data);
    } else if (e.type == kReport) {
        const uint8_t whom = r.u8(), layer = r.u8();
        if (!host || whom == kHostMember) {
            if (r.ok() && whom == session_.member()) take_report(r, layer);
            else ++stats_.refused;
            return true;
        }
        Guest* g = guest(e.member);
        if (g == nullptr || !r.ok() || e.data.size() > 300 || !has(g->watches, whom)) {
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
    now_ = now_us;
    if (session_.ended() || session_.member() == kNoMember) return;
    if (!session_.is_host() && !said_hello_) {
        said_hello_ = true;
        say(kHello, 0, true);  // (a host without the share takes no notice)
    }
    if (session_.is_host() && now_ - planned_ > kSecond) host_plan();
    send_own();
    for (const uint8_t m : watches_) tell(m, seen_[m]);
}

}  // namespace rac::net
