#pragma once
// rac/net/text_pad.h - an on-screen keyboard's model (docs/online-ui.md section 8): the keys for a kind of text, the cursor on
// them and the text so far, with no drawing. A game draws keys() as a grid with its own letters and frames, moves with the pad
// and hands a real keyboard's characters to type(): both fill the same text.
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace rac::net {

class TextPad {
public:
    enum class Kind {
        kCode,     // a session code: Crockford base32, upper case, its dash put in by itself; or, pasted, a full code
        kAddress,  // an address or a server's name, with a port
        kName,     // a player's name
    };
    enum class Move { kLeft, kRight, kUp, kDown };

    TextPad(Kind kind, std::string text, size_t max_size);

    const std::vector<std::string>& keys() const;  // the rows, one key a character (' ' is the space's key)
    size_t row() const { return row_; }
    size_t column() const { return column_; }
    char key() const { return keys()[row_][column_]; }
    void move(Move m);  // past an edge: round to the other side

    bool press() { return type(key()); }  // the key under the cursor
    bool type(char c);                    // a character from a real keyboard; false: not one of this kind, or no room
    void erase();                         // the last character
    bool paste(std::string_view text);    // the whole text replaced; false: not of this kind
    void shift();                         // small and capital letters (a name; nothing in the others)
    bool shifted() const { return shift_; }

    const std::string& text() const { return text_; }
    bool complete() const;  // worth confirming: a whole code, an address or a name that is not empty

private:
    Kind kind_;
    size_t max_;
    std::string text_;
    size_t row_ = 0, column_ = 0;
    bool shift_ = false;
};

}  // namespace rac::net
