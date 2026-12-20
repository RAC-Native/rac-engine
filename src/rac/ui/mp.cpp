#include "mp.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace rac::ui::mp {

void Selection::select(int wanted, int count, int visible) {
    visible = std::max(visible, 1);
    index = std::clamp(wanted, 0, std::max(0, count - 1));
    top = std::min(std::clamp(top, index - visible + 1, index), std::max(0, count - visible));
}
void Selection::move(int delta, int count, int visible) {
    select(static_cast<int>(std::clamp<int64_t>(int64_t(index) + delta, 0, std::max(count, 0))), count, visible);
}

void Browser::tab(Tab next) {
    if (tab_ == next) return;
    tab_ = next;
    rows_.clear();
    problem.clear();
    state_ = State::kSearching;
}
void Browser::cycle(int direction) {
    tab(static_cast<Tab>((static_cast<int>(tab_) + direction % 3 + 3) % 3));
}
const Game* Browser::current() const {
    return rows_.empty() ? nullptr : &rows_[cursor().index];
}
void Browser::select(int index) {
    auto& c = cursor();
    c.select(index, static_cast<int>(rows_.size()), visible_);
    if (auto* g = current()) {
        c.route = g->route;
        c.target = g->target;
    }
}
void Browser::move(int delta) {
    cursor().move(delta, static_cast<int>(rows_.size()), visible_);
    select(cursor().index);
}

void Browser::refresh(const net::DirectoryView& online, const std::vector<Local>& lan,
                      const std::vector<Recent>& recent, int visible, const Filter& filter) {
    visible_ = visible;
    problem.clear();
    rows_.clear();
    auto add = [&](Game game) {
        if (game.target.empty() || (filter.joinable_only && game.block != Block::kNone)) return;
        if (!filter.mode.empty() && game.mode != filter.mode) return;
        for (const auto& other : rows_)
            if (other.route == game.route && other.target == game.target) return;
        rows_.push_back(std::move(game));
    };
    if (tab_ == Tab::kOnline) {
        for (const auto& g : online.games) {
            Game r;
            r.name = g.name;
            r.target = g.id;
            r.mode = g.mode;
            r.map = g.map;
            r.build = g.build;
            r.players = g.players;
            r.capacity = g.max_players;
            r.password = g.password;
            r.relay = !g.code.empty();
            r.playing = g.playing;
            if (!g.compatible) r.block = Block::kBuild;
            else if (g.full()) r.block = Block::kFull;
            else if (!g.joinable()) r.block = Block::kClosed;
            // Keep the listed ID for joining. A local tag only supplies the measured round trip.
            for (const auto& [key, value] : g.extra)
                if (key == "tag" && !value.empty())
                    for (const auto& l : lan)
                        if (l.tag == value && l.server.rtt_us) r.ping_ms = l.server.rtt_us / 1000;
            add(std::move(r));
        }
    } else if (tab_ == Tab::kLan) {
        for (const auto& l : lan) {
            const auto& g = l.server;
            if (!g.address.valid()) continue;
            Game r;
            r.route = Route::kAddress;
            r.target = g.address.to_string();
            r.name = l.name.empty() ? r.target : l.name;
            r.build = g.build;
            r.capacity = g.max_players;
            r.players = g.players + 1;  // the host isn't a connection
            if (r.capacity) r.players = std::min(r.capacity, r.players);
            if (g.rtt_us) r.ping_ms = g.rtt_us / 1000;
            if (!g.compatible) r.block = Block::kBuild;
            else if (g.full()) r.block = Block::kFull;
            add(std::move(r));
        }
    } else {
        for (const auto& last : recent) {
            Game r;
            r.route = last.code ? Route::kCode : Route::kAddress;
            r.target = last.target;
            r.name = last.label;
            r.relay = last.code;
            add(std::move(r));
        }
    }
    std::stable_sort(rows_.begin(), rows_.end(), [&](const Game& a, const Game& b) {
        if ((a.block == Block::kNone) != (b.block == Block::kNone)) return a.block == Block::kNone;
        if (!filter.sort) return false;
        switch (*filter.sort) {
        case Column::kName: return a.name < b.name;
        case Column::kMode: return a.mode < b.mode;
        case Column::kMap: return a.map < b.map;
        case Column::kPlayers: return a.players > b.players;
        case Column::kPing: return a.ping_ms.value_or(UINT64_MAX) < b.ping_ms.value_or(UINT64_MAX);
        }
        return false;
    });
    state_ = rows_.empty() ? State::kEmpty : State::kRows;
    if (tab_ == Tab::kOnline) {
        problem = online.problem;
        if (online.off) state_ = State::kOffline;
        else if (!problem.empty() || online.state == net::Directory::State::kUnusable) state_ = State::kError;
        else if (online.state == net::Directory::State::kConnecting) state_ = State::kSearching;
        if (state_ != State::kRows) rows_.clear();
    }
    const auto& c = cursor();
    auto it = std::find_if(rows_.begin(), rows_.end(), [&](const Game& g) { return g.route == c.route && g.target == c.target; });
    select(it == rows_.end() ? c.index : static_cast<int>(it - rows_.begin()));
}

void Room::refresh(const std::vector<net::LobbyRow>& rows, int capacity, bool host, std::string server) {
    players.clear();
    free = std::max(0, capacity - static_cast<int>(rows.size()));
    archive_server = std::move(server);
    can_start = host && !rows.empty();
    for (const auto& r : rows) {
        bool couch = std::any_of(players.begin(), players.end(), [&](const Player& p) { return p.row.member == r.member; });
        players.push_back({r, couch, host && !r.host && !r.local && r.member != net::kNoMember && r.member != net::kHostMember});
        if (!r.host && !r.ready) can_start = false;
    }
}
bool Room::confirm_kick(uint8_t member) const {
    return std::any_of(players.begin(), players.end(), [&](const Player& p) { return p.kickable && p.row.member == member; });
}

namespace {
// Byte positions in validated UTF-8.
size_t next(const std::string& s, size_t i) {
    if (i < s.size()) ++i;
    while (i < s.size() && (s[i] & 0xc0) == 0x80) ++i;
    return i;
}
size_t previous(const std::string& s, size_t i) {
    if (i) --i;
    while (i && (s[i] & 0xc0) == 0x80) --i;
    return i;
}
}  // namespace

void ChatPane::append(Message message) {
    ++serial_;
    if (!open_ || offset_) unread_ = true;
    if (messages_.size() == net::kChatKept) messages_.pop_front();
    messages_.push_back(std::move(message));
}
void ChatPane::open(bool on) {
    if (on == open_) return;
    open_ = on;
    offset_ = 0;
    anchor_.reset();
    if (on) unread_ = false;
}
void ChatPane::scroll(int lines) {
    if (!open_ || !lines) return;
    offset_ = static_cast<int>(std::clamp<int64_t>(int64_t(offset_) + lines, 0, INT32_MAX));
    anchor_.reset();
}
float ChatPane::opacity(uint64_t now) const {
    if (open_) return 1;
    if (messages_.empty()) return 0;
    const auto at = messages_.back().line.at;
    const uint64_t age = now - std::min(now, at);
    return std::clamp((8'000'000.0f - float(age)) / 500'000.0f, 0.0f, 1.0f);
}
float ChatPane::slide(uint64_t now) const {
    if (messages_.empty() || offset_) return 0;
    const auto at = messages_.back().line.at;
    return std::max(0.0f, 1.0f - float(now - std::min(now, at)) / 120'000.0f);
}
std::vector<Line> ChatPane::lines(float width, float indent, int visible, const Measure& measure) {
    std::vector<Line> all;
    if (visible <= 0 || !measure) return all;
    uint64_t serial = serial_ - messages_.size();
    int anchored = -1;
    for (const Message& m : messages_) {
        ++serial;
        const auto& l = m.line;
        const std::string s = m.channel == Channel::kPlayer && !l.name.empty() ? l.name + ": " + l.text : l.text;
        size_t part = 0;
        for (size_t start = 0; start < s.size();) {
            size_t end = start, word = start;
            while (end < s.size()) {
                const auto n = next(s, end);
                if (measure(std::string_view(s).substr(start, n - start)) > width - (part ? indent : 0)) break;
                if (s[end] == ' ') word = end;
                end = n;
            }
            if (end == start) end = next(s, start);
            else if (end < s.size() && s[end] != ' ' && word > start) end = word;
            if (anchor_ && serial == anchor_->first && part <= anchor_->second) anchored = static_cast<int>(all.size());
            all.push_back({s.substr(start, end - start), serial, l.member, m.channel, part++ != 0});
            start = end;
            while (start < s.size() && s[start] == ' ') ++start;
        }
    }
    const int count = static_cast<int>(all.size()), max_offset = std::max(0, count - visible);
    if (anchor_) offset_ = max_offset - std::max(anchored, 0);
    offset_ = std::clamp(offset_, 0, max_offset);
    const int first = max_offset - offset_;
    anchor_.reset();
    if (offset_) {
        size_t part = 0;
        while (part < size_t(first) && all[first - part - 1].serial == all[first].serial) ++part;
        anchor_ = {all[first].serial, part};
    } else if (open_) unread_ = false;
    return {all.begin() + first, all.begin() + (count - offset_)};
}

namespace {
net::TextPad::Kind kind(Keyboard::Field f) {
    if (f == Keyboard::Field::kCode) return net::TextPad::Kind::kCode;
    if (f == Keyboard::Field::kAddress) return net::TextPad::Kind::kAddress;
    return net::TextPad::Kind::kName;
}
int rotate(int index, int delta, int count) {
    return (index + delta % count + count) % count;
}
}  // namespace

Keyboard::Keyboard(Field field, std::string text, size_t max_bytes)
    : field_(field), limit_(field == Field::kChat ? std::min(max_bytes, net::kMaxChatText) : max_bytes) {
    layer(0);
    insert(text);
}
void Keyboard::layer(int direction) {
    const bool words = field_ == Field::kChat || field_ == Field::kName;
    layer_ = rotate(layer_, direction, words ? 4 : field_ == Field::kAddress ? 2 : 1);
    net::TextPad pad(kind(field_), {}, limit_);
    if (layer_ == 1) pad.shift();
    auto layout = pad.keys();
    if (!words && layer_ == 1) layout = {"1234567890", "abcdef:.-_", "[]01234567"};
    if (layer_ == 2) layout = {"àáâäèéêëìí", "îïòóôöùúûü", "ñçß¿¡ÀÁÂÄÈ", "ÉÊËÌÍÎÏÒÓÔ", "ÖÙÚÛÜÑÇ.- "};
    if (layer_ == 3) layout = {"1234567890", ".,!?-+:/;'", "()[]{}<>_ ", "@#$%&*=\\|~"};
    keys_.clear();
    for (const auto& line : layout) {
        auto& row = keys_.emplace_back();
        for (size_t i = 0; i < line.size();) {
            const size_t j = next(line, i);
            row.push_back(line.substr(i, j - i));
            i = j;
        }
    }
    move(0, 0);
}
void Keyboard::move(int dx, int dy) {
    row_ = rotate(row_, dy, static_cast<int>(keys_.size()));
    column_ = rotate(column_, dx, static_cast<int>(keys_[row_].size()));
}
bool Keyboard::press() { return insert(keys_[row_][column_]); }
void Keyboard::seek(int direction) {
    auto step = [&] { caret_ = direction < 0 ? previous(value_, caret_) : next(value_, caret_); };
    if (!direction) return;
    step();
    if (field_ == Field::kCode && caret_ == 5 && value_[4] == '-') step();
}
bool Keyboard::insert(std::string_view text) {
    if (text.empty() || text.size() > limit_) return false;
    net::TextPad pad(kind(field_), {}, limit_);
    if (field_ == Field::kCode) {
        if (value_.empty() && text.size() > 8 && pad.paste(text)) {
            value_ = pad.text();  // full code, including the relay and optional key
            caret_ = value_.size();
            return true;
        }
        auto put = [&](std::string_view s) {
            for (char c : s) if (!pad.type(c)) return false;
            return true;
        };
        if (!put(std::string_view(value_).substr(0, caret_)) || !put(text)) return false;
        const size_t at = pad.text().size();
        if (!put(std::string_view(value_).substr(caret_))) return false;
        value_ = pad.text();
        caret_ = at;
        return true;
    }
    if (value_.size() > limit_ - text.size()) return false;
    if (field_ == Field::kAddress) {
        for (char c : text) if (!pad.type(c)) return false;
        text = pad.text();
    } else {
        // chat_text validates UTF-8 and strips controls. Preserve spaces at either side while editing.
        const std::string bounded = "." + std::string(text) + ".";
        if (net::chat_text(bounded, bounded.size()) != bounded) return false;
    }
    value_.insert(caret_, text);
    caret_ += text.size();
    return true;
}
void Keyboard::erase() {
    if (!caret_) return;
    const auto end = caret_;
    seek(-1);
    value_.erase(caret_, end - caret_);
    if (field_ == Field::kCode && value_.size() >= 5 && value_.size() < 8) {
        std::string remaining = std::exchange(value_, {});
        const auto at = caret_;
        caret_ = 0;
        insert(remaining);
        caret_ = std::min(at, value_.size());
    }
}
bool Keyboard::complete() const {
    return net::TextPad(kind(field_), value_, limit_).complete();
}

void Toasts::push(std::string text, uint64_t now, uint64_t duration) {
    if (!duration || text.empty()) return;
    visible(now);
    if (!queue_.empty() && queue_.back().text == text) queue_.pop_back();
    if (queue_.size() == 3) queue_.pop_front();
    queue_.push_back({std::move(text), now + duration});
}
const std::deque<Toast>& Toasts::visible(uint64_t now) {
    queue_.erase(std::remove_if(queue_.begin(), queue_.end(), [now](const Toast& t) { return now >= t.until_us; }), queue_.end());
    return queue_;
}
}  // namespace rac::ui::mp
