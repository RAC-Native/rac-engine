// rac::net's client of a network directory (directory.h).
#include "directory.h"

#include <algorithm>
#include <optional>

#include "code.h"
#include "json.h"

namespace rac::net {

namespace {
constexpr size_t kMaxGames = 200;

uint64_t backoff_us(int failures) { return std::min<uint64_t>(60, uint64_t{5} << std::min(failures - 1, 4)) * 1'000'000; }

// The length of the UTF-8 character at the start of s and its code point, or 0 if there is none (cut, overlong, a surrogate).
size_t character(std::string_view s, uint32_t& c) {
    const auto first = static_cast<unsigned char>(s[0]);
    const size_t n = first < 0x80 ? 1 : first >= 0xc2 && first < 0xe0 ? 2 : first >= 0xe0 && first < 0xf0 ? 3 : first >= 0xf0 && first < 0xf5 ? 4 : 0;
    if (n == 0 || n > s.size()) return 0;
    c = n == 1 ? first : first & (0x7fu >> n);
    for (size_t i = 1; i < n; ++i) {
        const auto next = static_cast<unsigned char>(s[i]);
        if ((next & 0xc0) != 0x80) return 0;
        c = (c << 6) | (next & 0x3f);
    }
    const bool bad = (n == 3 && c < 0x800) || (n == 4 && (c < 0x10000 || c > 0x10ffff)) || (c >= 0xd800 && c < 0xe000);
    return bad ? 0 : n;
}

// The text without what is not UTF-8 and without characters that control or reorder a line (C0 and C1 controls, zero-width,
// line breaks, direction), cut to max bytes at a character's start. It goes both ways: what a game sends, and what a server
// sends to be drawn.
std::string line(std::string_view text, size_t max) {
    std::string s;
    while (!text.empty()) {
        uint32_t c = 0;
        const size_t n = character(text, c);
        const bool hidden = c < 0x20 || (c >= 0x7f && c < 0xa0) || c == 0x061c || (c >= 0x200b && c <= 0x200f) ||
                            (c >= 0x2028 && c <= 0x202e) || (c >= 0x2060 && c <= 0x206f) || c == 0xfeff;
        if (n && !hidden) s += text.substr(0, n);
        text.remove_prefix(n ? n : 1);
    }
    if (s.size() > max) {
        while (max > 0 && (static_cast<unsigned char>(s[max]) & 0xc0) == 0x80) --max;
        s.resize(max);
    }
    const size_t first = s.find_first_not_of(' ');
    if (first == std::string::npos) return {};
    return s.substr(first, s.find_last_not_of(' ') - first + 1);
}

// "host[:port]" with the relay's default port made explicit, to compare two
std::string with_port(const std::string& relay) {
    const size_t colon = relay.rfind(':');
    const bool bare_ipv6 = colon != std::string::npos && relay.find(':') != colon && relay.back() != ']' && relay.front() != '[';
    if (colon == std::string::npos || relay.back() == ']' || bare_ipv6) return relay + ":" + std::to_string(kDefaultRelayPort);
    return relay;
}

std::string error_of(const HttpResponse& r, std::string* code = nullptr) {
    if (r.status == 0) return r.error.empty() ? "no answer" : r.error;
    Json body;
    if (Json::parse(r.body, body)) {
        const Json& e = body["error"];
        if (code) *code = e["code"].text();
        if (!e["message"].text().empty()) return line(e["message"].text(), 200);
    }
    return "the server answered " + std::to_string(r.status);
}

bool ok(const HttpResponse& r) { return r.status >= 200 && r.status < 300; }

std::optional<DirectoryGame> read_game(const Json& j, uint32_t game_id, const std::string& sim) {
    if (j["game_id"].whole(UINT32_MAX) != game_id) return std::nullopt;
    DirectoryGame g;
    g.id = line(j["id"].text(), 64);
    g.name = line(j["name"].text(), 48);
    g.mode = line(j["mode"].text(), 32);
    g.map = line(j["map"].text(), 48);
    g.build = line(j["build"].text(), 64);
    g.players = static_cast<int>(j["players"].whole(64));
    g.max_players = static_cast<int>(j["max_players"].whole(64));
    g.playing = j["state"].text() != "lobby";
    g.password = j["password"].flag();
    g.drop_in = j["drop_in"].flag();
    g.age_s = static_cast<uint32_t>(j["age_s"].whole(UINT32_MAX));
    g.compatible = j["protocol_major"].whole(UINT16_MAX) == kProtocolMajor && j["sim"].text() == sim;
    for (const auto& [key, value] : j["extra"].members)
        if (g.extra.size() < 16) g.extra.emplace_back(line(key, 32), line(value.text(), 64));
    SessionCode code;
    if (!parse_host_key(j["key"].text(), g.key)) return std::nullopt;
    const std::string_view text = j["join"]["code"].text();
    if (!text.empty()) {
        // the code alone, never one that names its own relay: the list must not send players elsewhere
        if (!parse_code(text, code) || !code.relay.empty() || code.key) return std::nullopt;
        g.code = std::string(text);
    } else {
        g.address = Address::parse(std::string(j["join"]["address"].text()));
        const bool ip = g.address.family == Address::Family::kIpv4 || g.address.family == Address::Family::kIpv6;
        if (!ip || g.address.port < 1024) return std::nullopt;
    }
    if (g.id.empty() || g.name.empty() || g.max_players == 0) return std::nullopt;
    return g;
}
}  // namespace

bool parse_directory_address(std::string_view text, DirectoryAddress& out) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    DirectoryAddress a;
    if (const size_t hash = text.find('#'); hash != std::string_view::npos) {
        std::string_view pin = text.substr(hash + 1);
        text = text.substr(0, hash);
        if (pin.substr(0, 7) != "sha256=") return false;
        pin.remove_prefix(7);
        if (pin.size() != 43) return false;
        for (const char c : pin)
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
        a.pin = std::string(pin);
    }
    if (const size_t scheme = text.find("://"); scheme != std::string_view::npos) {
        if (text.substr(0, scheme) != "https") return false;  // never in the clear
        text.remove_prefix(scheme + 3);
    }
    if (!text.empty() && text.back() == '/') text.remove_suffix(1);
    if (text.empty() || text.size() > 255) return false;
    for (const char c : text)  // a host and a port: no path, no user, no space
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == ':' ||
              c == '[' || c == ']'))
            return false;
    a.url = "https://" + std::string(text);
    out = std::move(a);
    return true;
}

Directory::Directory(DirectoryConfig config) : config_(std::move(config)) {
    for (const Capability& c : config_.hello.capabilities)
        if (c.id.rfind("sim:", 0) == 0) sim_ = c.id.substr(4);
    std::string error;
    if (!parse_directory_address(config_.server, server_)) error = "not a server address: " + line(config_.server, 80);
    else if (sim_.empty()) error = "this build names no simulation";
    else if (!config_.http) config_.http = open_https(&error);
    if (!config_.http || !error.empty()) {
        state_ = State::kUnusable;
        problem_ = error;
    }
}

Directory::~Directory() {
    if (!lobby_id_.empty()) send("DELETE", games_path() + "/" + lobby_id_, {}, token_);  // HttpClient's destructor sends it
}

uint64_t Directory::send(const char* method, const std::string& path, std::string body, const std::string& token) {
    return config_.http->send({method, server_.url + path, server_.pin, token, std::move(body)});
}

std::string Directory::games_path() const { return "/v1/games/" + std::to_string(config_.hello.game_id) + "/lobbies"; }

void Directory::fail(std::string& where, std::string what) {
    if (where == what) return;
    where = std::move(what);
    ++revision_;
}

void Directory::update(uint64_t now) {
    if (state_ == State::kUnusable) return;
    for (HttpResponse r; config_.http->poll(r);) {
        if (r.id == info_id_) {
            info_id_ = 0;
            on_info(r, now);
        } else if (r.id == list_id_) {
            list_id_ = 0;
            on_list(r, now);
        } else if (r.id == listing_id_) {
            listing_id_ = 0;
            on_listing(std::exchange(listing_ask_, Ask::kNothing), r, now);
        }
    }
    if (state_ == State::kConnecting) {
        if (!info_id_ && now >= next_info_) info_id_ = send("GET", "/v1/info");
        return;
    }
    if (state_ != State::kReady) return;
    if (browsing_ && !list_id_ && now >= next_list_) list_id_ = send("GET", games_path());
    update_listing(now);
}

void Directory::on_info(const HttpResponse& r, uint64_t now) {
    Json info;
    if (!ok(r) || !Json::parse(r.body, info) || info["service"].text() != "rac-native-network") {
        next_info_ = now + backoff_us(++info_failures_);
        fail(problem_, ok(r) ? "this is not a RAC Native Network server" : error_of(r));
        return;
    }
    ++revision_;
    bool v1 = false;
    for (const Json& v : info["api"].items) v1 = v1 || v.whole(1'000) == 1;
    if (!v1) {
        state_ = State::kUnusable;
        problem_ = "this server needs a newer version of the game";
        return;
    }
    name_ = line(info["name"].text(), 64);
    message_ = line(info["message"].text(), 200);
    relay_ = line(info["relay"].text(), 255);
    SessionCode check;
    if (!relay_.empty() && !(parse_code("0000000@" + relay_, check) && !check.key)) relay_.clear();  // not a host and port
    if (const uint64_t s = info["heartbeat_s"].whole(3600)) heartbeat_us_ = std::max<uint64_t>(s, 5) * 1'000'000;
    problem_.clear();
    state_ = State::kReady;
}

void Directory::browse(bool on) {
    if (browsing_ == on) return;
    browsing_ = on;
    next_list_ = 0;
    if (!on && !games_.empty()) {
        games_.clear();
        ++revision_;
    }
}

void Directory::on_list(const HttpResponse& r, uint64_t now) {
    next_list_ = now + config_.refresh_us;
    if (!browsing_) return;
    Json body;
    if (!ok(r) || !Json::parse(r.body, body)) {
        fail(problem_, error_of(r));  // the last list stays: a moment without the server is not an empty network
        next_list_ = now + std::max(config_.refresh_us, backoff_us(1));
        return;
    }
    games_.clear();
    for (const Json& j : body["lobbies"].items) {
        if (games_.size() == kMaxGames) break;
        if (auto g = read_game(j, config_.hello.game_id, sim_); g && g->id != lobby_id_) games_.push_back(std::move(*g));
    }
    problem_.clear();
    ++revision_;
}

std::string Directory::join_code(const DirectoryGame& game) const {
    return game.code.empty() || relay_.empty() ? std::string() : game.code + "@" + relay_ + "#" + format_host_key(game.key);
}

void Directory::publish(DirectoryEntry e) {
    e.name = line(e.name, 48);
    e.mode = line(e.mode, 32);
    e.map = line(e.map, 48);
    if (e.extra.size() > 16) e.extra.resize(16);
    for (auto& [key, value] : e.extra) {
        key = line(key, 32);
        value = line(value, 64);
    }
    if (wanted_ && e == entry_) return;
    wanted_ = true;
    refused_ = false;
    entry_ = std::move(e);
}

void Directory::unpublish() {
    wanted_ = refused_ = false;
    entry_ = {};
    if (!publish_problem_.empty()) fail(publish_problem_, {});
}

std::string Directory::entry_json(bool create) const {
    std::string s = "{\"name\":" + json_quote(entry_.name) + ",\"mode\":" + json_quote(entry_.mode) + ",\"map\":" + json_quote(entry_.map) +
                    ",\"build\":" + json_quote(line(config_.hello.build, 64)) + ",\"players\":" + std::to_string(entry_.players) +
                    ",\"max_players\":" + std::to_string(entry_.max_players) + ",\"state\":" + (entry_.playing ? "\"playing\"" : "\"lobby\"") +
                    ",\"password\":" + (entry_.password ? "true" : "false") + ",\"drop_in\":" + (entry_.drop_in ? "true" : "false") + ",\"extra\":{";
    for (size_t i = 0; i < entry_.extra.size(); ++i)
        s += (i ? "," : "") + json_quote(entry_.extra[i].first) + ":" + json_quote(entry_.extra[i].second);
    s += "}";
    if (create) {
        SessionCode code;
        if (!entry_.port) parse_code(entry_.code, code);
        const std::optional<HostKey>& key = entry_.port ? entry_.key : code.key;
        if (key) s += ",\"key\":" + json_quote(format_host_key(*key));
        s += ",\"sim\":" + json_quote(sim_) + ",\"protocol_major\":" + std::to_string(kProtocolMajor);
        if (entry_.port) s += ",\"port\":" + std::to_string(entry_.port);
        else s += ",\"code\":" + json_quote(entry_.code.substr(0, entry_.code.find_first_of("@#")));
    }
    return s + "}";
}

void Directory::update_listing(uint64_t now) {
    if (listing_id_) return;
    // listed under another code or port, or not wanted any more: off the list first
    if (!lobby_id_.empty() && (!wanted_ || sent_.code != entry_.code || sent_.port != entry_.port || sent_.key != entry_.key)) {
        listing_id_ = send("DELETE", games_path() + "/" + lobby_id_, {}, token_);
        listing_ask_ = Ask::kForget;
        lobby_id_.clear();  // whatever the answer: without a heartbeat it goes by itself
        token_.clear();
        next_listing_ = 0;
        ++revision_;
        return;
    }
    if (!wanted_ || refused_) return;
    if (!lobby_id_.empty()) {
        // a change goes out after a second at least, so a lobby filling up is not a burst of requests
        const bool changed = !(sent_ == entry_) && now + heartbeat_us_ >= next_listing_ + 1'000'000;
        if (now < next_listing_ && !(changed && listing_failures_ == 0)) return;
        listing_id_ = send("PATCH", games_path() + "/" + lobby_id_, entry_json(false), token_);
        listing_ask_ = Ask::kUpdate;
        sent_ = entry_;
        return;
    }
    if (now < next_listing_ || (entry_.code.empty() && !entry_.port)) return;  // the relay has not given the code yet
    if (!entry_.port) {
        SessionCode c;
        if (!parse_code(entry_.code, c) || c.relay.empty() || relay_.empty() || with_port(c.relay) != with_port(relay_)) {
            refused_ = true;
            return fail(publish_problem_, "this game is not on the server's relay");
        }
        if (!c.key) {
            refused_ = true;
            return fail(publish_problem_, "the code is not a full one: the host's key is missing");
        }
    } else if (!entry_.key) {
        refused_ = true;
        return fail(publish_problem_, "the host's key is missing");
    }
    listing_id_ = send("POST", games_path(), entry_json(true));
    listing_ask_ = Ask::kCreate;
    sent_ = entry_;
}

void Directory::on_listing(Ask ask, const HttpResponse& r, uint64_t now) {
    if (ask == Ask::kForget) return;
    if (ok(r)) {
        if (ask == Ask::kCreate) {
            Json body;
            Json::parse(r.body, body);
            lobby_id_ = line(body["lobby"]["id"].text(), 64);
            token_ = line(body["token"].text(), 256);
            const bool plain = lobby_id_.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-_") == std::string::npos;
            if (lobby_id_.empty() || !plain || token_.empty()) {  // it becomes part of a path
                lobby_id_.clear();
                token_.clear();
                refused_ = true;
                return fail(publish_problem_, "the server's answer makes no sense");
            }
            ++revision_;
        }
        listing_failures_ = 0;
        next_listing_ = now + heartbeat_us_;
        return fail(publish_problem_, {});
    }
    if (ask == Ask::kUpdate && (r.status == 404 || r.status == 403)) {  // the server restarted, or we were silent too long
        lobby_id_.clear();
        token_.clear();
        next_listing_ = 0;
        ++revision_;
        return;
    }
    // 400: the same request would fail again. Anything else (no answer, 409 while our old entry expires, 429, 503) may pass
    if (r.status == 400) refused_ = true;
    next_listing_ = now + backoff_us(++listing_failures_);
    fail(publish_problem_, error_of(r));
}

}  // namespace rac::net
