#pragma once
// rac/net/json.h - the little JSON the network directory's client needs (directory.h): a strict, bounded reader of a whole
// text, and the writer's one hard part, the string. What it reads comes from a server, so depth and size are limited and
// a malformed text gives nothing rather than a part.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rac::net {

struct Json {
    enum class Kind : uint8_t { kNull, kBool, kNumber, kString, kArray, kObject };
    Kind kind = Kind::kNull;
    bool boolean = false;
    double number = 0;
    std::string string;
    std::vector<Json> items;                               // an array's
    struct Member;
    std::vector<Member> members;                           // an object's, in order

    // a member of an object; a shared null when it is not there or this is no object
    const Json& operator[](std::string_view key) const;
    // the value when it has the kind asked for, otherwise the default
    std::string_view text() const { return kind == Kind::kString ? std::string_view(string) : std::string_view(); }
    bool flag() const { return kind == Kind::kBool && boolean; }
    uint64_t whole(uint64_t max) const;  // a whole number from 0 to max; anything else is 0

    static bool parse(std::string_view text, Json& out);
};

struct Json::Member {
    std::string key;
    Json value;
};

std::string json_quote(std::string_view text);  // with its quotes; the text is UTF-8

}  // namespace rac::net
