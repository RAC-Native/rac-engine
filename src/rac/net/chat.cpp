// rac::net's Chat and ChatBox (chat.h): message types 32 .. 34 on the Session.
#include "chat.h"

#include <algorithm>

#include "wire.h"

namespace rac::net {

namespace {

enum : uint32_t {
    kSay = 32,   // guest -> host, reliable: u16 n, n bytes of UTF-8
    kLine = 33,  // host -> members, reliable: u32 number, u8 member, u8 n, n bytes of name, u16 n, n bytes of text
    kAsk = 34,   // guest -> host, reliable, empty: the lines kept, please
};
constexpr uint32_t kBurst = 5;              // lines a member may send at once
constexpr uint64_t kGiveBackUs = 1'000'000;  // then one a second

void put(Writer& w, std::string_view s) { w.bytes(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }
bool get(Reader& r, size_t n, std::string& out) {
    if (!r.ok() || r.left() < n) return false;
    out.resize(n);
    for (size_t i = 0; i < n; ++i) out[i] = static_cast<char>(r.u8());
    return r.ok();
}

// the character at `i` (its bytes; 0: not valid UTF-8 there)
size_t character(std::string_view s, size_t i, uint32_t& c) {
    const auto b = [&](size_t k) { return static_cast<uint8_t>(s[i + k]); };
    const uint8_t first = b(0);
    if (first < 0x80) return c = first, 1;
    const size_t n = first >= 0xf0 ? 4 : first >= 0xe0 ? 3 : 2;
    if (first < 0xc2 || first > 0xf4 || i + n > s.size()) return 0;
    c = first & (0x7f >> n);
    for (size_t k = 1; k < n; ++k) {
        if ((b(k) & 0xc0) != 0x80) return 0;
        c = c << 6 | (b(k) & 0x3f);
    }
    const bool longer = (n == 3 && c < 0x800) || (n == 4 && c < 0x10000);
    return longer || c > 0x10ffff || (c >= 0xd800 && c < 0xe000) ? 0 : n;
}

}  // namespace

std::string chat_text(std::string_view text, size_t max) {
    std::string out;
    for (size_t i = 0; i < text.size();) {
        uint32_t c = 0;
        const size_t n = character(text, i, c);
        if (n == 0) {
            ++i;
            continue;
        }
        // (controls, line ends, and the marks that turn the writing's direction: a line stays one line, read as written)
        const bool control = c < 0x20 || (c >= 0x7f && c < 0xa0) || (c >= 0x200b && c <= 0x200f) || (c >= 0x2028 && c <= 0x202e) ||
                             (c >= 0x2060 && c <= 0x206f) || c == 0xfeff;
        if (control) {
            if ((c == '\t' || c == '\n') && !out.empty() && out.back() != ' ' && out.size() < max) out += ' ';
        } else if (!(c == ' ' && out.empty())) {
            if (out.size() + n > max) break;
            out.append(text, i, n);
        }
        i += n;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

Chat::Chat(Session& session) : session_(session) {}

void Chat::add(ChatLine line) {
    line.at = now_;
    const auto at = std::upper_bound(lines_.begin(), lines_.end(), line,
                                     [](const ChatLine& a, const ChatLine& b) { return a.number < b.number; });
    if (at != lines_.begin() && std::prev(at)->number == line.number) return;  // (had already: asked for, and sent meanwhile)
    lines_.insert(at, std::move(line));
    while (lines_.size() > kChatKept) lines_.pop_front();
}

void Chat::send_line(uint8_t to, const ChatLine& line) {
    std::vector<uint8_t> body;
    Writer w(body);
    w.u32(line.number);
    w.u8(line.member);
    w.u8(static_cast<uint8_t>(line.name.size()));
    put(w, line.name);
    w.u16(static_cast<uint16_t>(line.text.size()));
    put(w, line.text);
    session_.send(to, Channel::kReliable, kLine, body.data(), body.size());
}

void Chat::send_lines(uint8_t to) {
    for (const ChatLine& line : lines_) send_line(to, line);
}

void Chat::host_take(uint8_t member, std::string_view text) {
    ChatLine line;
    line.text = chat_text(text);
    if (line.text.empty()) return;
    if (member != kHostMember) {
        auto r = std::find_if(rates_.begin(), rates_.end(), [&](const Rate& x) { return x.member == member; });
        if (r == rates_.end()) r = rates_.insert(rates_.end(), {member, kBurst, now_});
        while (r->left < kBurst && now_ - r->given_at >= kGiveBackUs) ++r->left, r->given_at += kGiveBackUs;
        if (r->left == kBurst) r->given_at = now_;
        if (r->left == 0) {
            ++stats_.dropped;
            return;
        }
        --r->left;
    }
    line.number = lines_.empty() ? 1 : lines_.back().number + 1;
    line.member = member;
    for (const SessionPlayer& p : session_.roster().players)
        if (p.member == member && p.local_index == 0) line.name = chat_text(p.name, kMaxNameSize);
    send_line(kAllMembers, line);
    add(std::move(line));
}

bool Chat::say(std::string_view text) {
    const std::string line = chat_text(text);
    if (line.empty() || session_.ended() || session_.member() == kNoMember) return false;
    if (session_.is_host()) {
        host_take(kHostMember, line);
        ++stats_.said;
        return true;
    }
    std::vector<uint8_t> body;
    Writer w(body);
    w.u16(static_cast<uint16_t>(line.size()));
    put(w, line);
    if (!session_.send(kHostMember, Channel::kReliable, kSay, body.data(), body.size())) return false;
    ++stats_.said;
    return true;
}

bool Chat::on_event(const SessionEvent& e) {
    if (e.kind == SessionEvent::Kind::kMemberLeft) asks_.left(e.member);
    if (e.kind != SessionEvent::Kind::kMessage || e.type < kFirstChatMessageType || e.type > kLastChatMessageType) return false;
    Reader r(e.data.data(), e.data.size());
    if (session_.is_host() && e.type == kSay) {
        std::string text;
        if (!get(r, r.u16(), text)) ++stats_.refused;
        else host_take(e.member, text);
    } else if (session_.is_host() && e.type == kAsk) {
        if (asks_.ask(e.member, now_)) send_lines(e.member);
    } else if (!session_.is_host() && e.member == kHostMember && e.type == kLine) {
        ChatLine line;
        line.number = r.u32();
        line.member = r.u8();
        if (line.number == 0 || !get(r, r.u8(), line.name) || !get(r, r.u16(), line.text)) {
            ++stats_.refused;
            return true;
        }
        line.name = chat_text(line.name, kMaxNameSize);
        line.text = chat_text(line.text);
        if (!line.text.empty()) add(std::move(line));
    } else {
        ++stats_.refused;
    }
    return true;
}

void Chat::update(uint64_t now_us) {
    now_ = now_us;
    if (session_.is_host()) asks_.due(now_, [this](uint8_t member) { send_lines(member); });
    if (asked_ || session_.is_host() || session_.ended() || session_.member() == kNoMember) return;
    session_.send(kHostMember, Channel::kReliable, kAsk, nullptr, 0);  // (refused by a host without a chat: no other try)
    asked_ = true;
}

void ChatBox::open() {
    if (typing_) return;
    typing_ = true;
    text_.clear();
}

void ChatBox::close() {
    if (!typing_) return;
    typing_ = false;
    letting_go_ = true;
    text_.clear();
}

void ChatBox::type(uint32_t c, bool repeat) {
    if (!typing_ || (repeat && opening_) || c < 0x20) return;
    std::string one;
    if (c < 0x80) one = static_cast<char>(c);
    else if (c < 0x800) one = {static_cast<char>(0xc0 | c >> 6), static_cast<char>(0x80 | (c & 0x3f))};
    else if (c < 0x10000) one = {static_cast<char>(0xe0 | c >> 12), static_cast<char>(0x80 | (c >> 6 & 0x3f)), static_cast<char>(0x80 | (c & 0x3f))};
    else if (c < 0x110000)
        one = {static_cast<char>(0xf0 | c >> 18), static_cast<char>(0x80 | (c >> 12 & 0x3f)), static_cast<char>(0x80 | (c >> 6 & 0x3f)),
               static_cast<char>(0x80 | (c & 0x3f))};
    if (c != ' ' && chat_text(one).empty()) return;
    if (text_.size() + one.size() <= kMaxChatText) text_ += one;
}

void ChatBox::paste(std::string_view text) {
    if (typing_) text_ += chat_text(text, kMaxChatText - text_.size());
}

void ChatBox::erase() {
    while (!text_.empty() && (static_cast<uint8_t>(text_.back()) & 0xc0) == 0x80) text_.pop_back();
    if (!text_.empty()) text_.pop_back();
}

std::string ChatBox::take() {
    std::string out = chat_text(text_);
    close();
    return out;
}

void ChatBox::keys(bool* keys, size_t count, bool chat_held, bool may_open) {
    if (letting_go_) {
        eaten_.assign(keys, keys + count);
        letting_go_ = false;
        held_ = chat_held;
    }
    if (chat_held && !held_ && !typing_ && may_open) open(), opening_ = true;
    if (!chat_held) opening_ = false;
    held_ = chat_held;
    if (typing_) {
        eaten_.clear();
        std::fill(keys, keys + count, false);
        return;
    }
    for (size_t i = 0; i < count && i < eaten_.size(); ++i) {
        eaten_[i] = eaten_[i] && keys[i];
        if (eaten_[i]) keys[i] = false;
    }
}

float ChatBox::visible(uint64_t now) const {
    if (typing_) return 1.0f;
    if (!ever_ || now < shown_at_) return ever_ ? 1.0f : 0.0f;
    const uint64_t t = now - shown_at_;
    if (t <= kShownUs) return 1.0f;
    return t >= kShownUs + kFadeUs ? 0.0f : 1.0f - static_cast<float>(t - kShownUs) / static_cast<float>(kFadeUs);
}

}  // namespace rac::net
