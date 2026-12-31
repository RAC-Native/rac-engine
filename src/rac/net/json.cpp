// rac::net's JSON reader (json.h).
#include "json.h"

#include <charconv>
#include <locale>
#include <sstream>
#include <string>
#include <utility>

namespace rac::net {

namespace {
constexpr int kMaxDepth = 16;
constexpr int kMaxValues = 100'000;  // a value takes far more memory than the two characters it can be written in

// The number [p, end) starts with, and where it ends; null when there is none. T: double, a template so that the test below
// can be asked at all. Apple's library (Xcode 16) has std::from_chars for whole numbers only: there the token is cut out by
// JSON's own grammar and read by a stream in the "C" locale.
template <class T>
const char* read_number(const char* p, const char* end, T& v) {
    if constexpr (requires { std::from_chars(p, end, v).ptr; }) {
        const auto r = std::from_chars(p, end, v);
        return r.ec == std::errc() ? r.ptr : nullptr;
    } else {
        const auto digits = [&](const char* q) {
            while (q != end && *q >= '0' && *q <= '9') ++q;
            return q;
        };
        const char* q = digits(*p == '-' ? p + 1 : p);
        if (q != end && *q == '.') q = digits(q + 1);
        if (q != end && (*q == 'e' || *q == 'E')) {
            const char* x = q + 1;
            if (x != end && (*x == '+' || *x == '-')) ++x;
            if (const char* last = digits(x); last != x) q = last;
        }
        std::istringstream in(std::string(p, q));
        in.imbue(std::locale::classic());
        return in >> v ? q : nullptr;
    }
}

struct Parser {
    const char* p;
    const char* end;
    int values = 0;

    void space() {
        while (p != end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p;
    }
    bool word(std::string_view w) {
        if (static_cast<size_t>(end - p) < w.size() || std::string_view(p, w.size()) != w) return false;
        p += w.size();
        return true;
    }
    bool hex4(uint32_t& v) {
        if (end - p < 4) return false;
        const auto r = std::from_chars(p, p + 4, v, 16);
        if (r.ec != std::errc() || r.ptr != p + 4) return false;
        p += 4;
        return true;
    }
    static void utf8(std::string& s, uint32_t c) {
        if (c < 0x80) {
            s += static_cast<char>(c);
        } else if (c < 0x800) {
            s += static_cast<char>(0xc0 | (c >> 6));
            s += static_cast<char>(0x80 | (c & 63));
        } else if (c < 0x10000) {
            s += static_cast<char>(0xe0 | (c >> 12));
            s += static_cast<char>(0x80 | ((c >> 6) & 63));
            s += static_cast<char>(0x80 | (c & 63));
        } else {
            s += static_cast<char>(0xf0 | (c >> 18));
            s += static_cast<char>(0x80 | ((c >> 12) & 63));
            s += static_cast<char>(0x80 | ((c >> 6) & 63));
            s += static_cast<char>(0x80 | (c & 63));
        }
    }
    bool escape(std::string& s) {
        if (p == end) return false;
        switch (*p++) {
            case '"': s += '"'; return true;
            case '\\': s += '\\'; return true;
            case '/': s += '/'; return true;
            case 'b': s += '\b'; return true;
            case 'f': s += '\f'; return true;
            case 'n': s += '\n'; return true;
            case 'r': s += '\r'; return true;
            case 't': s += '\t'; return true;
            case 'u': break;
            default: return false;
        }
        uint32_t c = 0, low = 0;
        if (!hex4(c)) return false;
        if (c >= 0xdc00 && c < 0xe000) return false;  // a low surrogate alone
        if (c >= 0xd800 && c < 0xdc00) {
            if (!word("\\u") || !hex4(low) || low < 0xdc00 || low >= 0xe000) return false;
            c = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00);
        }
        utf8(s, c);
        return true;
    }
    bool str(std::string& s) {
        if (p == end || *p != '"') return false;
        ++p;
        while (p != end && *p != '"') {
            if (static_cast<unsigned char>(*p) < 0x20) return false;
            if (*p != '\\') {
                s += *p++;
                continue;
            }
            ++p;
            if (!escape(s)) return false;
        }
        return p != end && *p++ == '"';
    }
    bool number(double& v) {
        // from_chars also reads "inf" and "nan", which JSON does not have
        if (p == end || (*p != '-' && (*p < '0' || *p > '9'))) return false;
        if (*p == '-' && (end - p < 2 || p[1] < '0' || p[1] > '9')) return false;
        const char* q = read_number(p, end, v);
        if (!q) return false;
        p = q;
        return true;
    }
    bool value(Json& out, int depth) {
        if (depth > kMaxDepth || ++values > kMaxValues) return false;
        space();
        if (p == end) return false;
        if (*p == '"') {
            out.kind = Json::Kind::kString;
            return str(out.string);
        }
        if (*p == '[' || *p == '{') {
            const bool object = *p++ == '{';
            const char close = object ? '}' : ']';
            out.kind = object ? Json::Kind::kObject : Json::Kind::kArray;
            space();
            if (p != end && *p == close) return ++p, true;
            for (;;) {
                std::string key;
                if (object) {
                    space();
                    if (!str(key)) return false;
                    space();
                    if (p == end || *p++ != ':') return false;
                }
                Json v;
                if (!value(v, depth + 1)) return false;
                if (object) out.members.push_back({std::move(key), std::move(v)});
                else out.items.push_back(std::move(v));
                space();
                if (p == end) return false;
                if (*p == close) return ++p, true;
                if (*p++ != ',') return false;
            }
        }
        if (word("null")) return true;
        if (word("true") || word("false")) {
            out.kind = Json::Kind::kBool;
            out.boolean = p[-2] == 'u';  // tr-u-e, fal-s-e
            return true;
        }
        out.kind = Json::Kind::kNumber;
        return number(out.number);
    }
};
}  // namespace

const Json& Json::operator[](std::string_view key) const {
    static const Json none;
    for (const Member& m : members)
        if (m.key == key) return m.value;
    return none;
}

uint64_t Json::whole(uint64_t max) const {
    // 2^53: above it a double skips whole numbers
    if (kind != Kind::kNumber || !(number >= 0) || number > 9007199254740992.0) return 0;
    const auto v = static_cast<uint64_t>(number);
    return static_cast<double>(v) == number && v <= max ? v : 0;
}

bool Json::parse(std::string_view text, Json& out) {
    Parser parser{text.data(), text.data() + text.size()};
    Json v;
    if (!parser.value(v, 0)) return false;
    parser.space();
    if (parser.p != parser.end) return false;
    out = std::move(v);
    return true;
}

std::string json_quote(std::string_view text) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string s = "\"";
    for (const char c : text) {
        const auto u = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\') {
            s += '\\';
            s += c;
        } else if (u < 0x20) {
            s += "\\u00";
            s += kHex[u >> 4];
            s += kHex[u & 15];
        } else {
            s += c;
        }
    }
    return s + '"';
}

}  // namespace rac::net
