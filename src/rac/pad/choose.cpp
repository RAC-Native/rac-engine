// rac/pad/choose.cpp — which gamepad each player plays with (choose.h, docs/pad-choose.md).
#include "rac/pad/choose.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

namespace rac::pad {

namespace {
constexpr float kActive = 0.3f;  // an axis this far from its first reading: the pad is in use (rac1's #98 rule)
constexpr float kHeld = 0.5f;    // this far: held (a press, for listen and for the lead)

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
}  // namespace

std::string short_name(const std::string& name) {
    const std::string n = lower(name);
    auto has = [&](const char* w) { return n.find(w) != std::string::npos; };
    if (has("dualsense edge")) return "DualSense Edge";
    if (has("dualsense") || has("ps5")) return "DualSense";
    if (has("dualshock 4") || has("ps4")) return "DualShock 4";
    if (has("dualshock 3") || has("ps3")) return "DualShock 3";
    if (has("xbox") || has("xinput") || has("x-box")) return "Xbox";
    if (has("switch pro") || has("pro controller")) return "Switch Pro";
    if (has("joy-con")) return "Joy-Con";
    if (has("8bitdo")) return "8BitDo";
    if (has("steam deck")) return "Steam Deck";
    if (has("steam")) return "Steam";
    std::string s = name.empty() ? std::string("Gamepad") : name;
    if (s.size() > 14) {
        s.resize(14);
        while (!s.empty() && s.back() == ' ') s.pop_back();
    }
    return s;
}

void Chooser::set_players(int n) {
    n = std::clamp(n, 1, kMaxPlayers);
    if (n == players_) return;
    players_ = n;
    lost_.fill(false);
    deal();
}

const Chooser::Seen* Chooser::find(const Choice& c) const {
    if (c.kind != Choice::Kind::kPad) return nullptr;
    for (const Seen& s : seen_)
        if (s.guid == c.guid && s.nth == c.nth) return &s;
    return nullptr;
}

void Chooser::update(const std::vector<Present>& pads) {
    ++frame_;
    // the pads gone (or another model in the same handle: GLFW reuses its slots)
    seen_.erase(std::remove_if(seen_.begin(), seen_.end(),
                               [&](const Seen& s) {
                                   for (const Present& p : pads)
                                       if (p.handle == s.handle && p.guid == s.guid) return false;
                                   return true;
                               }),
                seen_.end());
    int pressed_now = -1;  // (a pad pressed this frame, the first in the list's order: listen's)
    for (const Present& p : pads) {
        auto it = std::find_if(seen_.begin(), seen_.end(), [&](const Seen& s) { return s.handle == p.handle; });
        if (it == seen_.end()) {  // (newly connected)
            Seen s;
            s.handle = p.handle;
            s.guid = p.guid;
            s.name = p.name;
            s.order = ++order_;
            // its place among the pads of its model: the first place free. A pad keeps its place while connected, and one
            // connected again takes back the place it left (two pads of one model: unplugging the first does not make the
            // second "the first", so the players' choices do not swap - Windows test of rac1 PR #204, 2026-12-16)
            for (s.nth = 0;; ++s.nth) {
                bool used = false;
                for (const Seen& o : seen_) used |= o.guid == s.guid && o.nth == s.nth;
                if (!used) break;
            }
            std::copy(std::begin(p.axes), std::end(p.axes), s.first);
            seen_.push_back(std::move(s));
            it = seen_.end() - 1;
        }
        Seen& s = *it;
        bool held = false;
        for (int b = 0; b < kButtons; ++b) held |= p.buttons[b];
        for (int a = 0; a < kAxes; ++a) held |= std::fabs(p.axes[a] - s.first[a]) > kHeld;
        for (int a = 0; a < kAxes && !s.active; ++a) s.active = std::fabs(p.axes[a] - s.first[a]) > kActive;
        s.active |= held;
        s.was_held = s.held;
        s.held = held;
        if (held && !s.was_held) s.pressed = frame_;
        if (!held) s.muted = false;
    }
    std::sort(seen_.begin(), seen_.end(), [](const Seen& a, const Seen& b) { return a.order < b.order; });
    for (const Seen& s : seen_)
        if (pressed_now < 0 && s.pressed == frame_ && !s.muted) pressed_now = s.handle;
    if (listen_player_ > 0) {
        if (pressed_now >= 0) {
            Seen& s = *std::find_if(seen_.begin(), seen_.end(), [&](const Seen& x) { return x.handle == pressed_now; });
            Choice c;
            c.kind = Choice::Kind::kPad;
            c.guid = s.guid;
            c.nth = s.nth;
            c.name = s.name;
            const Choice old = choice_[listen_player_];
            for (int q = 1; q <= kMaxPlayers; ++q)
                if (q != listen_player_ && choice_[q] == c) choice_[q] = old;  // (a swap)
            choice_[listen_player_] = c;
            s.muted = true;
            ++revision_;
            listen_player_ = 0;
            listen_result_ = 1;
        } else if (--listen_left_ <= 0) {
            listen_player_ = 0;
            listen_result_ = 2;
        }
    }
    deal();
}

void Chooser::deal() {
    for (int p = 0; p <= kMaxPlayers; ++p) {
        pads_[p].clear();
        lead_[p] = -1;
    }
    std::vector<int> taken;
    auto is_taken = [&](int h) { return std::find(taken.begin(), taken.end(), h) != taken.end(); };
    // a pad chosen by its player: that player's alone
    for (int p = 1; p <= players_; ++p)
        if (const Seen* s = find(choice_[p])) {
            taken.push_back(s->handle);
            if (!s->muted) pads_[p].push_back(s->handle);
        }
    // Auto players 2..: one pad each, kept while it is there and free
    for (int p = 2; p <= players_; ++p) {
        if (choice_[p].kind != Choice::Kind::kAuto) continue;
        int h = dealt_[p];
        bool ok = false;
        for (const Seen& s : seen_) ok |= s.handle == h;
        if (h >= 0 && !ok) {  // (its pad unplugged: it waits for a pad connected after that, not player 1's)
            lost_[p] = true;
            lost_order_[p] = order_;
        }
        if (!ok || is_taken(h)) {
            h = -1;
            for (const Seen& s : seen_)
                if (!is_taken(s.handle) && !(lost_[p] && s.order <= lost_order_[p])) {
                    h = s.handle;
                    break;
                }
        }
        if (h >= 0 && h != dealt_[p]) lost_[p] = false;
        dealt_[p] = h;
        if (h < 0) continue;
        taken.push_back(h);
        const auto it = std::find_if(seen_.begin(), seen_.end(), [&](const Seen& s) { return s.handle == h; });
        if (!it->muted) pads_[p].push_back(h);
    }
    // player 1 on Auto (or its pad away): every other pad, those in use when there is more than one
    if (choice_[1].kind == Choice::Kind::kAuto || (choice_[1].kind == Choice::Kind::kPad && find(choice_[1]) == nullptr)) {
        int free = 0;
        for (const Seen& s : seen_) free += !is_taken(s.handle);
        for (const Seen& s : seen_)
            if (!is_taken(s.handle) && !s.muted && (free == 1 || s.active)) pads_[1].push_back(s.handle);
    }
    for (int p = 1; p <= players_; ++p) {
        uint64_t best = 0;
        for (const int h : pads_[p]) {
            const auto it = std::find_if(seen_.begin(), seen_.end(), [&](const Seen& s) { return s.handle == h; });
            if (lead_[p] < 0 || it->pressed > best) {
                lead_[p] = h;
                best = it->pressed;
            }
        }
    }
}

const std::vector<int>& Chooser::pads(int player) const {
    static const std::vector<int> none;
    return player >= 1 && player <= players_ ? pads_[player] : none;
}

int Chooser::lead(int player) const { return player >= 1 && player <= players_ ? lead_[player] : -1; }

bool Chooser::muted(int handle) const {
    for (const Seen& s : seen_)
        if (s.handle == handle) return s.muted;
    return false;
}

Choice Chooser::choice(int player) const { return player >= 1 && player <= kMaxPlayers ? choice_[player] : Choice{}; }

void Chooser::set_choice(int player, const Choice& c) {
    if (player < 1 || player > kMaxPlayers) return;
    if (choice_[player] == c && choice_[player].name == c.name) return;
    if (c.kind == Choice::Kind::kPad)
        for (int q = 1; q <= kMaxPlayers; ++q)
            if (q != player && choice_[q] == c) choice_[q] = choice_[player];  // (a swap)
    choice_[player] = c;
    lost_[player] = false;
    ++revision_;
    deal();
}

Choice Chooser::step(int player, int dir, bool with_none) const {
    std::vector<Choice> all;
    all.push_back(Choice{});
    for (const Seen& s : seen_) {
        Choice c;
        c.kind = Choice::Kind::kPad;
        c.guid = s.guid;
        c.nth = s.nth;
        c.name = s.name;
        all.push_back(c);
    }
    const Choice now = choice(player);
    if (now.kind == Choice::Kind::kPad && find(now) == nullptr) all.insert(all.begin() + 1, now);
    if (with_none) {
        Choice c;
        c.kind = Choice::Kind::kNone;
        all.push_back(c);
    }
    int i = 0;
    for (int k = 0; k < static_cast<int>(all.size()); ++k)
        if (all[k] == now) i = k;
    const int n = static_cast<int>(all.size());
    return all[((i + (dir < 0 ? -1 : 1)) % n + n) % n];
}

std::string Chooser::label(const Choice& c) const {
    if (c.kind != Choice::Kind::kPad) return "";
    if (const Seen* s = find(c))
        for (const Entry& e : list())
            if (e.handle == s->handle) return e.label;
    return short_name(c.name);
}

bool Chooser::present(const Choice& c) const { return c.kind != Choice::Kind::kPad || find(c) != nullptr; }

void Chooser::listen(int player, int frames) {
    listen_player_ = player >= 1 && player <= kMaxPlayers && frames > 0 ? player : 0;
    listen_left_ = frames;
    listen_result_ = 0;
    // (a pad held as the listen starts - the press that asked for it - counts only once let go and pressed again: a press
    // is a button or stick going from free to held, update's edge)
}

int Chooser::listen_result() {
    const int r = listen_result_;
    listen_result_ = 0;
    return r;
}

std::vector<Entry> Chooser::list() const {
    std::vector<Entry> out;
    for (const Seen& s : seen_) {
        Entry e;
        e.handle = s.handle;
        e.guid = s.guid;
        e.nth = s.nth;
        e.name = s.name;
        e.label = short_name(s.name);
        for (int p = 1; p <= players_; ++p)
            if (std::find(pads_[p].begin(), pads_[p].end(), s.handle) != pads_[p].end() || find(choice_[p]) == &s ||
                (p >= 2 && dealt_[p] == s.handle && choice_[p].kind == Choice::Kind::kAuto))
                e.player = e.player == 0 ? p : e.player;
        out.push_back(std::move(e));
    }
    // two with the same short name: numbered ("DualSense", "DualSense 2")
    for (size_t i = 0; i < out.size(); ++i) {
        int same = 0, before = 0;
        const std::string base = short_name(out[i].name);
        for (size_t j = 0; j < out.size(); ++j)
            if (short_name(out[j].name) == base) {
                ++same;
                before += j < i;
            }
        if (same > 1 && before > 0) {
            std::string num = " " + std::to_string(before + 1);
            std::string b = base.substr(0, 14 - num.size());
            while (!b.empty() && b.back() == ' ') b.pop_back();
            out[i].label = b + num;
        }
    }
    return out;
}

std::string Chooser::save() const {
    std::ostringstream o;
    for (int p = 1; p <= kMaxPlayers; ++p) {
        const Choice& c = choice_[p];
        o << "player " << p << ' ';
        if (c.kind == Choice::Kind::kAuto) o << "auto";
        else if (c.kind == Choice::Kind::kNone) o << "none";
        else o << "pad " << c.guid << ' ' << c.nth << ' ' << c.name;
        o << '\n';
    }
    return o.str();
}

void Chooser::load(const std::string& text) {
    std::array<Choice, kMaxPlayers + 1> got{};
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream l(line);
        std::string word, kind;
        int p = 0;
        if (!(l >> word >> p >> kind) || word != "player" || p < 1 || p > kMaxPlayers) continue;
        Choice c;
        if (kind == "none") c.kind = Choice::Kind::kNone;
        else if (kind == "pad") {
            c.kind = Choice::Kind::kPad;
            if (!(l >> c.guid >> c.nth) || c.guid.empty() || c.nth < 0) continue;
            std::getline(l >> std::ws, c.name);
        } else if (kind != "auto") continue;
        got[p] = c;
    }
    choice_ = got;
    ++revision_;
    deal();
}

}  // namespace rac::pad
