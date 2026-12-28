// rac::ui::mp's GameChat (game_chat.h)
#include "game_chat.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace rac::ui::mp {

namespace {
using net::ScreenQuality;

constexpr float kMargin = 8, kGap = 6;
constexpr uint64_t kSlideUs = 180'000, kSaidUs = 6'000'000, kFadeUs = 1'000'000;
const char* const kLayouts[] = {"beside", "over", "hidden"};
const char* const kSides[] = {"bottom", "right", "left"};

int cycle(int v, int step, int count) { return ((v + step) % count + count) % count; }
template <class E>
void next(E& v, int step, int count) { v = static_cast<E>(cycle(static_cast<int>(v), step, count)); }

// a shape as large as it goes in a box, in its middle
Box fit(const Box& in, float aspect) {
    const float w = std::min(in.w, in.h * aspect), h = w / aspect;
    return {in.x + (in.w - w) / 2, in.y + (in.h - h) / 2, w, h};
}
Box between(const Box& a, const Box& b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.w + (b.w - a.w) * t, a.h + (b.h - a.h) * t};
}
bool has_values(ChatAct a) { return a == ChatAct::kShareQuality || a == ChatAct::kWatchQuality || a == ChatAct::kQuality || a == ChatAct::kLayout || a == ChatAct::kSide; }
}  // namespace

GameChat::Kept& GameChat::kept(uint8_t member) {
    for (Kept& k : kept_)
        if (k.member == member) return k;
    kept_.push_back({});
    kept_.back().member = member;
    return kept_.back();
}
const GameChat::Kept* GameChat::find(uint8_t member) const {
    for (const Kept& k : kept_)
        if (k.member == member) return &k;
    return nullptr;
}
const ChatTile* GameChat::tile(uint8_t member) const {
    for (const ChatTile& t : view_.tiles)
        if (t.who.member == member) return &t;
    return nullptr;
}
ChatTile* GameChat::tile(uint8_t member) { return const_cast<ChatTile*>(static_cast<const GameChat*>(this)->tile(member)); }

// ---- each frame ----
void GameChat::update(const std::vector<ChatPerson>& people, net::ScreenShare* share, uint64_t now_us) {
    const uint64_t since = now_ != 0 && now_us > now_ ? now_us - now_ : 0;
    now_ = now_us;
    std::erase_if(kept_, [&](const Kept& k) { return std::none_of(people.begin(), people.end(), [&](const ChatPerson& p) { return p.member == k.member; }); });
    view_.session = !people.empty();
    view_.available = share != nullptr && share->available();

    if (view_.available) {
        share->share_as(settings_.share, settings_.smooth);
        if (share->watched_as() != settings_.watch) share->watch_as(settings_.watch);
        share->upload_limit(settings_.upload_kbps);
        if (offer_) share->offer(*offer_);
        for (const uint8_t m : chosen_) share->watch_as(m, kept(m).takes);
        for (const auto& [m, on] : asked_) share->watch(m, on);
        for (const auto& [m, rows] : rows_) share->shown(m, rows);
    }
    offer_.reset();
    chosen_.clear(), asked_.clear(), rows_.clear();

    std::vector<ChatTile> tiles;
    for (const bool self : {true, false})
        for (const ChatPerson& p : people) {
            if (p.self != self) continue;
            ChatTile t;
            t.who = p;
            Kept& k = kept(p.member);
            if (view_.available) {
                const net::ScreenShared* s = share->shared_by(p.member);
                t.shares = self ? share->offering() : s != nullptr;
                if (s != nullptr) t.watchers = static_cast<int>(s->watchers.size()), t.gives = s->most;
                if (self) t.gives = settings_.share, t.flow = share->sending();
                if (!self && t.shares && !k.shares) {
                    k.put_away = false;
                    news_.push_back(p.name);
                }
                if (!self && t.shares && settings_.watch_all && !k.put_away && !share->watching(p.member)) share->watch(p.member, true);
                t.watched = !self && share->watching(p.member);
                if (t.watched) t.flow = share->coming(p.member);
            }
            k.shares = t.shares;
            t.takes = k.takes;
            if (!k.said.text.empty()) {
                const uint64_t age = now_us - std::min(k.said.at, now_us);
                if (age < kSaidUs) t.said = k.said.text, t.said_opacity = std::min(1.0f, static_cast<float>(kSaidUs - age) / static_cast<float>(kFadeUs));
                else k.said.text.clear();
            }
            if (const ChatTile* was = tile(p.member)) t.aspect = was->aspect, t.box = was->box, t.picture = was->picture;
            tiles.push_back(std::move(t));
        }
    view_.tiles = std::move(tiles);
    smooth_can_ = settings_.share == ScreenQuality::kAuto || settings_.share >= ScreenQuality::kMedium;

    if (large_ >= 0) {
        const ChatTile* t = tile(static_cast<uint8_t>(large_));
        if (t == nullptr || !t->watched) large_ = -1;
    }
    // the windows follow what is watched
    uint8_t closed = 0;
    while (windows_.take_closed(closed)) act({ChatAct::kWatch, closed});
    for (const screen::Window& w : std::vector<screen::Window>(windows_.all())) {
        const ChatTile* t = tile(w.id);
        if (t == nullptr || !t->watched || t->who.member == large_) windows_.close(w.id);
    }
    if (settings_.layout == ChatLayout::kOver) {
        for (const ChatTile& t : view_.tiles)
            if (t.watched && t.who.member != large_ && !windows_.is_open(t.who.member)) windows_.open(t.who.member);
    } else {
        windows_.close_all();
    }
    const float step = static_cast<float>(since) / static_cast<float>(kSlideUs);
    view_.shown = std::clamp(view_.shown + (wants_strip() ? step : -step), 0.0f, 1.0f);
    if (!view_.session) view_.shown = 0;
    if (!view_.session) view_.open = false;
    check_focus();
}

bool GameChat::wants_strip() const {
    if (!view_.session) return false;
    if (view_.open || beside_ || large_ >= 0) return true;
    return settings_.layout == ChatLayout::kBeside && std::any_of(view_.tiles.begin(), view_.tiles.end(), [](const ChatTile& t) { return t.watched; });
}

void GameChat::lay(float width, float height, int window_rows, float aspect, const net::ScreenFeed* feed) {
    if (!(width > 0) || !(height > 0) || !(aspect > 0)) return;
    view_.canvas = {0, 0, width, height};
    windows_.screen(width, height, kMargin);
    if (feed != nullptr)
        for (ChatTile& t : view_.tiles)
            if (t.watched)
                if (const auto p = feed->picture(t.who.member); p != nullptr && p->aspect >= 0.25f && p->aspect <= 8) {
                    t.aspect = p->aspect;
                    windows_.shape(t.who.member, p->aspect);
                }
    for (ChatTile& t : view_.tiles)
        if (t.who.self) t.aspect = aspect;

    // the strip, and what it leaves
    const float share = static_cast<float>(settings_.size) / 100, in = view_.shown;
    const bool low = settings_.side == ChatSide::kBottom;
    // (upright, a column wide enough for tiles as tall as the ones of the row, but never half of a narrow window)
    const float thick = low ? height * share : std::min(height * share * 16 / 9, width * 0.4f);
    const Box all = view_.canvas;
    Box rest = all;
    view_.strip = {};
    if (in > 0) {
        if (low) {
            view_.strip = {0, height - thick * in, width, thick};
            rest.h -= thick * in;
        } else {
            view_.strip = {settings_.side == ChatSide::kRight ? width - thick * in : -thick * (1 - in), 0, thick, height};
            rest.w -= thick * in;
            if (settings_.side == ChatSide::kLeft) rest.x = thick * in;
        }
    }
    view_.over = large_ < 0 && settings_.layout != ChatLayout::kBeside;
    view_.page = rest;
    const Box whole = fit(all, aspect);
    view_.game = view_.over || in == 0 ? whole : fit(rest, aspect);
    lay_strip(feed);

    for (const ChatTile& t : view_.tiles)
        if (t.watched) rows_.emplace_back(t.who.member, t.picture.h > 0 ? std::max(1, static_cast<int>(std::lround(t.picture.h / height * static_cast<float>(window_rows)))) : 1);
}

void GameChat::lay_strip(const net::ScreenFeed*) {
    for (ChatTile& t : view_.tiles) t.box = t.picture = {}, t.large = t.game = false;
    if (view_.strip.w > 0) {
        const bool low = settings_.side == ChatSide::kBottom;
        const int n = static_cast<int>(view_.tiles.size());
        const float along = (low ? view_.strip.w : view_.strip.h) - 2 * kMargin - kGap * static_cast<float>(n - 1);
        // 16:9 tiles, all of one size, in a row in the strip's middle
        float w = 0, h = 0;
        if (low) h = std::min(view_.strip.h - 2 * kMargin, along / static_cast<float>(n) * 9 / 16), w = h * 16 / 9;
        else w = std::min(view_.strip.w - 2 * kMargin, along / static_cast<float>(n) * 16 / 9), h = w * 9 / 16;
        const float pitch = (low ? w : h) + kGap, total = pitch * static_cast<float>(n) - kGap;
        float at = ((low ? view_.strip.w : view_.strip.h) - total) / 2;
        for (ChatTile& t : view_.tiles) {
            t.box = low ? Box{view_.strip.x + at, view_.strip.y + (view_.strip.h - h) / 2, w, h} : Box{view_.strip.x + (view_.strip.w - w) / 2, view_.strip.y + at, w, h};
            t.picture = fit(t.box, t.aspect);
            at += pitch;
        }
    }
    view_.windows = settings_.layout == ChatLayout::kOver && !view_.open && !beside_;
    if (view_.windows)
        for (ChatTile& t : view_.tiles)
            if (const screen::Window* w = windows_.find(t.who.member)) t.box = t.picture = {w->x, w->y, w->w, w->h};
    if (large_ < 0) return;
    ChatTile* t = tile(static_cast<uint8_t>(large_));
    if (t == nullptr) return;
    // the two change places
    const Box place = view_.page;
    const Box from = t->box;
    t->large = true;
    t->box = between(from.w > 0 ? from : place, place, view_.shown);
    t->picture = fit(t->box, t->aspect);
    for (ChatTile& own : view_.tiles)
        if (own.who.self && own.box.w > 0) own.game = true, view_.game = own.picture;
}

void GameChat::say(uint8_t member, std::string text, uint64_t now_us) {
    if (tile(member) != nullptr) kept(member).said = {std::move(text), now_us};
}

bool GameChat::take_news(std::string& name) {
    if (news_.empty()) return false;
    name = std::move(news_.front());
    news_.erase(news_.begin());
    return true;
}

// ---- the player ----
void GameChat::open(bool on) {
    if (on && !view_.session) return;
    if (on && !view_.open) {
        // on what they most likely came for: a screen not watched yet, or their own
        view_.focus = {ChatAct::kShare, net::kNoMember};
        for (const ChatTile& t : view_.tiles)
            if (!t.who.self && t.shares && !t.watched) {
                view_.focus = {ChatAct::kWatch, t.who.member};
                break;
            }
    }
    view_.open = on;
    check_focus();
}

std::vector<ChatItem> GameChat::bar() const {
    std::vector<ChatItem> v;
    v.reserve(8);
    const auto add = [&](ChatAct a) { v.push_back({a, net::kNoMember}); };
    if (view_.available) {
        add(ChatAct::kShare);
        add(ChatAct::kShareQuality);
        if (smooth_can_) add(ChatAct::kShareSmooth);
        add(ChatAct::kWatchQuality);
        add(ChatAct::kWatchAll);
    }
    add(ChatAct::kLayout);
    add(ChatAct::kSide);
    add(ChatAct::kText);
    return v;
}

std::vector<ChatItem> GameChat::choices(uint8_t member) const {
    std::vector<ChatItem> v;
    v.reserve(5);
    const ChatTile* t = tile(member);
    if (t == nullptr || t->who.self) return v;
    if (t->shares) v.push_back({ChatAct::kWatch, member});
    if (t->watched) {
        v.push_back({ChatAct::kLarge, member});
        v.push_back({ChatAct::kQuality, member});
        if (settings_.layout == ChatLayout::kOver && member != large_) v.push_back({ChatAct::kPlace, member});
    }
    if (t->who.removable) v.push_back({ChatAct::kRemove, member});
    return v;
}

std::vector<ChatItem> GameChat::all() const {
    std::vector<ChatItem> v = bar();
    for (const ChatTile& t : view_.tiles)
        for (const ChatItem& i : choices(t.who.member)) v.push_back(i);
    return v;
}

// what it was on may be gone: the same player's first, or the bar's
void GameChat::check_focus() {
    const std::vector<ChatItem> v = all();
    if (std::find(v.begin(), v.end(), view_.focus) != v.end()) return;
    const auto same = std::find_if(v.begin(), v.end(), [&](const ChatItem& i) { return i.member == view_.focus.member; });
    view_.focus = same != v.end() ? *same : v.front();
}

void GameChat::focus(ChatItem item) {
    const std::vector<ChatItem> v = all();
    if (std::find(v.begin(), v.end(), item) != v.end()) view_.focus = item;
}

void GameChat::move(int dx, int dy) {
    const std::vector<ChatItem> v = all();
    const auto it = std::find(v.begin(), v.end(), view_.focus);
    if (it == v.end()) return check_focus();
    int i = static_cast<int>(it - v.begin());
    const int n = static_cast<int>(v.size());
    if (dx != 0) {  // inside its own row
        int a = i, b = i;
        while (a > 0 && v[static_cast<size_t>(a - 1)].member == v[static_cast<size_t>(i)].member) --a;
        while (b + 1 < n && v[static_cast<size_t>(b + 1)].member == v[static_cast<size_t>(i)].member) ++b;
        i = a + cycle(i - a, dx > 0 ? 1 : -1, b - a + 1);
    }
    if (dy != 0) {
        const uint8_t row = v[static_cast<size_t>(i)].member;
        for (int k = 0; k < n && v[static_cast<size_t>(i)].member == row; ++k) i = cycle(i, dy > 0 ? 1 : -1, n);
        while (i > 0 && v[static_cast<size_t>(i - 1)].member == v[static_cast<size_t>(i)].member) --i;
    }
    view_.focus = v[static_cast<size_t>(i)];
}

std::optional<ChatItem> GameChat::act(ChatItem item, int step) {
    ChatTile* t = tile(item.member);
    if (!has_values(item.act)) step = 1;
    switch (item.act) {
    case ChatAct::kNone: break;
    case ChatAct::kShare: {
        ChatTile* own = !view_.tiles.empty() && view_.tiles.front().who.self ? &view_.tiles.front() : nullptr;
        if (own == nullptr || !view_.available) break;
        own->shares = !own->shares;
        offer_ = own->shares;
        break;
    }
    case ChatAct::kShareQuality: next(settings_.share, step, net::kScreenQualities); break;
    case ChatAct::kShareSmooth: settings_.smooth = !settings_.smooth; break;
    case ChatAct::kWatchQuality: next(settings_.watch, step, net::kScreenQualities); break;
    case ChatAct::kWatchAll: settings_.watch_all = !settings_.watch_all; break;
    case ChatAct::kLayout: next(settings_.layout, step, 3); break;
    case ChatAct::kSide: next(settings_.side, step, 3); break;
    case ChatAct::kWatch:
        if (t == nullptr || t->who.self || (!t->shares && !t->watched)) break;
        t->watched = !t->watched;
        kept(item.member).put_away = !t->watched;
        asked_.emplace_back(item.member, t->watched);
        if (!t->watched && large_ == item.member) large_ = -1;
        break;
    case ChatAct::kLarge:
        if (t == nullptr || t->who.self || !t->shares) break;
        if (!t->watched) act({ChatAct::kWatch, item.member});
        large_ = large_ == item.member ? -1 : item.member;
        break;
    case ChatAct::kQuality: {
        if (t == nullptr || t->who.self) break;
        // (first "as the others'", then the qualities)
        std::optional<ScreenQuality>& q = kept(item.member).takes;
        const int v = cycle(q ? static_cast<int>(*q) + 1 : 0, step, net::kScreenQualities + 1);
        q = v == 0 ? std::nullopt : std::optional<ScreenQuality>(static_cast<ScreenQuality>(v - 1));
        t->takes = q;
        chosen_.push_back(item.member);
        break;
    }
    case ChatAct::kText:
    case ChatAct::kPlace:
    case ChatAct::kRemove: return item;
    }
    return std::nullopt;
}

// ---- its choices ----
void GameChat::set(const Settings& s) {
    settings_ = s;
    settings_.size = std::clamp(s.size, kSmallest, kLargest);
    settings_.upload_kbps = std::clamp(s.upload_kbps, 100, 1'000'000);
}

std::string GameChat::settings() const {
    char s[200];
    std::snprintf(s, sizeof s, "layout=%s side=%s size=%d all=%d share=%s smooth=%d watch=%s upload=%d", kLayouts[static_cast<int>(settings_.layout)],
                  kSides[static_cast<int>(settings_.side)], settings_.size, settings_.watch_all ? 1 : 0, net::screen_quality_name(settings_.share),
                  settings_.smooth ? 1 : 0, net::screen_quality_name(settings_.watch), settings_.upload_kbps);
    return s;
}

void GameChat::set_settings(std::string_view line) {
    Settings s = settings_;
    while (!line.empty()) {
        const size_t end = std::min(line.find(' '), line.size());
        const std::string_view word = line.substr(0, end);
        line.remove_prefix(std::min(end + 1, line.size()));
        const size_t eq = word.find('=');
        if (eq == std::string_view::npos) continue;
        const std::string_view key = word.substr(0, eq);
        const std::string value(word.substr(eq + 1));
        const int number = std::atoi(value.c_str());
        if (key == "layout") {
            for (int i = 0; i < 3; ++i)
                if (value == kLayouts[i]) s.layout = static_cast<ChatLayout>(i);
        } else if (key == "side") {
            for (int i = 0; i < 3; ++i)
                if (value == kSides[i]) s.side = static_cast<ChatSide>(i);
        } else if (key == "size" && number > 0) s.size = number;
        else if (key == "all") s.watch_all = number != 0;
        else if (key == "share") s.share = net::screen_quality_from(value);
        else if (key == "smooth") s.smooth = number != 0;
        else if (key == "watch") s.watch = net::screen_quality_from(value);
        else if (key == "upload" && number > 0) s.upload_kbps = number;
    }
    set(s);
    told_ = settings_;
}

bool GameChat::settings_changed() {
    if (settings_ == told_) return false;
    told_ = settings_;
    return true;
}

}  // namespace rac::ui::mp
