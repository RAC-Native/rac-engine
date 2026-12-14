// rac::net's TextPad (text_pad.h).
#include "text_pad.h"

#include <algorithm>

#include "code.h"

namespace rac::net {

namespace {

constexpr size_t kCodeSize = 8;  // "K7QM-2XA"

char upper(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; }
bool printable(char c) { return c >= 0x20 && c < 0x7f; }
bool address_char(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '.' || c == ':' || c == '-' || c == '[' || c == ']';
}

// the last character, all its bytes when it has more than one (UTF-8: a name set elsewhere)
void drop_last(std::string& s) {
    while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xc0) == 0x80) s.pop_back();
    if (!s.empty()) s.pop_back();
}

}  // namespace

TextPad::TextPad(Kind kind, std::string text, size_t max_size) : kind_(kind), max_(max_size), text_(std::move(text)) {
    while (text_.size() > max_) drop_last(text_);
}

const std::vector<std::string>& TextPad::keys() const {
    static const std::vector<std::string> code = {"01234567", "89ABCDEF", "GHJKMNPQ", "RSTVWXYZ"};
    static const std::vector<std::string> address = {"1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm.:_"};
    static const std::vector<std::string> small = {"1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm._ "};
    static const std::vector<std::string> capital = {"1234567890", "QWERTYUIOP", "ASDFGHJKL-", "ZXCVBNM._ "};
    return kind_ == Kind::kCode ? code : kind_ == Kind::kAddress ? address : shift_ ? capital : small;
}

void TextPad::move(Move m) {
    const std::vector<std::string>& k = keys();
    const size_t rows = k.size(), columns = k[row_].size();  // (every row of a kind has the same length)
    switch (m) {
        case Move::kLeft: column_ = (column_ + columns - 1) % columns; break;
        case Move::kRight: column_ = (column_ + 1) % columns; break;
        case Move::kUp: row_ = (row_ + rows - 1) % rows; break;
        case Move::kDown: row_ = (row_ + 1) % rows; break;
    }
}

bool TextPad::type(char c) {
    if (kind_ == Kind::kCode) {
        if (c == '-' || c == ' ') return true;  // (the dash is put in by itself)
        c = upper(c);
        if (c == 'O') c = '0';  // (Crockford's rules, as parse_code)
        if (c == 'I' || c == 'L') c = '1';
        const std::vector<std::string>& k = keys();
        if (std::none_of(k.begin(), k.end(), [c](const std::string& r) { return r.find(c) != std::string::npos; })) return false;
        if (text_.size() >= kCodeSize || text_.size() + (text_.size() == 4 ? 2 : 1) > max_) return false;
        if (text_.size() == 4) text_ += '-';
        text_ += c;
        return true;
    }
    if (kind_ == Kind::kAddress) {
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        if (!address_char(c) && c != '_') return false;
    }
    if (!printable(c) || text_.size() >= max_) return false;
    text_ += c;
    return true;
}

void TextPad::erase() {
    drop_last(text_);
    if (kind_ == Kind::kCode && text_.size() == 5 && text_.back() == '-') text_.pop_back();
}

bool TextPad::paste(std::string_view text) {
    while (!text.empty() && static_cast<unsigned char>(text.front()) <= ' ') text.remove_prefix(1);
    while (!text.empty() && static_cast<unsigned char>(text.back()) <= ' ') text.remove_suffix(1);
    if (text.empty() || text.size() > max_ || !std::all_of(text.begin(), text.end(), printable)) return false;
    if (kind_ == Kind::kCode) {
        SessionCode c;
        if (!parse_code(text, c)) return false;
    } else if (kind_ == Kind::kAddress && text.find(' ') != std::string_view::npos) {
        return false;
    }
    text_ = text;  // (as it is: a full code's key has both small and capital letters)
    return true;
}

void TextPad::shift() {
    if (kind_ == Kind::kName) shift_ = !shift_;
}

bool TextPad::complete() const {
    if (kind_ != Kind::kCode) return text_.find_first_not_of(' ') != std::string::npos;
    SessionCode c;
    return parse_code(text_, c);
}

}  // namespace rac::net
