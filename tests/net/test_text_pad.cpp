// rac/net/text_pad.h: a code typed by pad alone and by a real keyboard (its dash, Crockford's letters, its end), a full code
// pasted, an address, a name with small and capital letters; the cursor round the edges; the limits.
#include <rac/net/text_pad.h>

#include <rac/net/code.h>

#include "check.h"

using namespace rac::net;
using Move = TextPad::Move;

namespace {

// the cursor to a key, by moves alone, then pressed
bool press(TextPad& p, char c) {
    for (size_t r = 0; r < p.keys().size(); ++r) {
        for (size_t k = 0; k < p.keys()[p.row()].size(); ++k) {
            if (p.key() == c) return p.press();
            p.move(Move::kRight);
        }
        p.move(Move::kDown);
    }
    return false;
}

void test_code() {
    const std::string code = format_code(0x12345678u);
    TextPad p(TextPad::Kind::kCode, "", 160);
    CHECK(!p.complete());
    for (char c : code)
        if (c != '-') CHECK(press(p, c));
    CHECK(p.text() == code && p.complete());
    CHECK(!p.press() && p.text() == code);  // (whole: no room for more)
    for (int i = 0; i < 3; ++i) p.erase();
    CHECK(p.text() == code.substr(0, 4) && !p.complete());  // (the dash goes with the letter after it)
    for (char c : code.substr(4)) CHECK(p.type(static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c)));
    CHECK(p.text() == code);

    TextPad q(TextPad::Kind::kCode, "", 160);
    CHECK(q.type('o') && q.type('I') && q.type('l') && q.text() == "011" && !q.type('u') && !q.type('@'));
    HostKey key{};
    key[0] = 0xab;
    const std::string full = format_code(7, "relay.example.org", &key);
    CHECK(q.paste(" " + full + "\n") && q.text() == full && q.complete());
    CHECK(!q.paste("hello") && q.text() == full);
    TextPad small(TextPad::Kind::kCode, "", 20);
    CHECK(!small.paste(full));
    // every key of the pad is a letter of a code
    TextPad e(TextPad::Kind::kCode, "", 160);
    size_t keys = 0;
    for (const std::string& r : e.keys())
        for (char c : r) {
            SessionCode s;
            CHECK(r.size() == e.keys()[0].size() && parse_code(std::string("000000") + c, s));
            ++keys;
        }
    CHECK(keys == 32);
}

void test_others() {
    TextPad a(TextPad::Kind::kAddress, "", 20);
    for (char c : std::string("192.168.1.20:47100")) CHECK(press(a, c));
    CHECK(a.text() == "192.168.1.20:47100" && a.complete());
    CHECK(!a.type(' ') && !a.type('/') && a.type('A') && a.text().back() == 'a');
    CHECK(a.type('b') && !a.type('c') && a.text().size() == 20);
    CHECK(!a.paste("a b") && a.paste("[::1]:47100") && a.text() == "[::1]:47100");

    TextPad n(TextPad::Kind::kName, "", 12);
    n.shift();
    CHECK(press(n, 'R'));
    n.shift();
    for (char c : std::string("atchet")) CHECK(press(n, c));
    CHECK(n.text() == "Ratchet" && n.complete());
    for (int i = 0; i < 9; ++i) n.erase();
    CHECK(n.text().empty() && !n.complete() && n.type(' ') && !n.complete());

    TextPad u(TextPad::Kind::kName, "Da\xc3\xacno", 12);  // (a name set elsewhere: a letter of two bytes goes whole)
    u.erase();
    u.erase();
    u.erase();
    CHECK(u.text() == "Da");
    CHECK(TextPad(TextPad::Kind::kName, "Da\xc3\xacno", 3).text() == "Da");

    TextPad m(TextPad::Kind::kName, "", 12);
    m.move(Move::kLeft);
    CHECK(m.key() == '0');
    m.move(Move::kUp);
    CHECK(m.key() == ' ');
    m.move(Move::kRight);
    m.move(Move::kDown);
    CHECK(m.key() == '1' && m.row() == 0 && m.column() == 0);
}

}  // namespace

int main() {
    test_code();
    test_others();
    return finish("net_text_pad");
}
