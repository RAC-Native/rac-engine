// rac/net/chat_archive.h: the host's copy of the chat on a network server, against a small server of chat logs. Lines go in
// order, each once, in batches; a server that does not answer gets them later; one that restarts gets a new log and the lines
// it had not taken; one that keeps no chat turns the copy off; the log is closed at the end.
#include <rac/net/chat_archive.h>
#include <rac/net/json.h>

#include <deque>
#include <string>
#include <vector>

#include "check.h"

using namespace rac::net;

namespace {
constexpr uint64_t kSecond = 1'000'000;

struct Logs {
    bool on = true, silent = false, refuse_lines = false;
    std::string key;
    int opened = 0;
    std::string id, token;
    std::vector<uint32_t> kept;  // the numbers, in order
    std::vector<std::string> texts;
    std::vector<HttpRequest> asked;
    bool closed = false;
};

class FakeLogs final : public HttpClient {
public:
    explicit FakeLogs(Logs& logs) : s_(logs) {}
    uint64_t send(HttpRequest r) override {
        s_.asked.push_back(r);
        HttpResponse a;
        a.id = ++id_;
        const std::string path = r.url.substr(r.url.find('/', 8));
        if (s_.silent) {
            a.error = "no route";
        } else if (r.method == "POST" && path == "/v1/games/1/chats") {
            if (!s_.on) a.status = 404;
            else if (!s_.key.empty() && r.bearer != s_.key) a.status = 403;
            else {
                ++s_.opened;
                s_.id = "000000000000000" + std::to_string(s_.opened), s_.token = "t" + std::to_string(s_.opened);
                a.status = 201, a.body = R"({"id":")" + s_.id + R"(","token":")" + s_.token + R"("})";
            }
        } else if (r.method == "POST" && !s_.id.empty() && path == "/v1/games/1/chats/" + s_.id + "/lines") {
            if (r.bearer != s_.token || s_.refuse_lines) a.status = 403;
            else {
                Json j;
                CHECK(Json::parse(r.body, j));
                CHECK(j["lines"].items.size() <= ChatArchive::kBatch);
                for (const Json& l : j["lines"].items) {
                    const auto n = static_cast<uint32_t>(l["n"].whole(UINT32_MAX));
                    if (!s_.kept.empty() && n <= s_.kept.back()) continue;
                    s_.kept.push_back(n), s_.texts.emplace_back(l["text"].text());
                }
                a.status = 200, a.body = R"({"kept":1})";
            }
        } else if (r.method == "DELETE" && path == "/v1/games/1/chats/" + s_.id && r.bearer == s_.token) {
            s_.closed = true, a.status = 204;
        } else {
            a.status = 404, a.body = R"({"error":{"code":"not_found","message":"no such chat log"}})";
        }
        answers_.push_back(std::move(a));
        return id_;
    }
    bool poll(HttpResponse& out) override {
        if (answers_.empty()) return false;
        out = std::move(answers_.front());
        answers_.pop_front();
        return true;
    }

private:
    Logs& s_;
    std::deque<HttpResponse> answers_;
    uint64_t id_ = 0;
};

ChatArchiveConfig config(Logs& logs) {
    ChatArchiveConfig c;
    c.game_id = 1;
    c.server = "rac.example.org";
    c.title = "Veldin together";
    c.build = "test";
    c.mode = "coop";
    c.http = std::make_unique<FakeLogs>(logs);
    return c;
}

// the host's chat: its last twenty lines, as Chat keeps them
struct HostChat {
    std::deque<ChatLine> lines;
    uint32_t n = 0;
    void say(const std::string& who, const std::string& text) {
        lines.push_back({++n, 1, who, text, 0});
        if (lines.size() > kChatKept) lines.pop_front();
    }
};

void run(ChatArchive& a, HostChat& c, uint64_t& now, int frames) {
    for (int i = 0; i < frames; ++i) a.update(c.lines, now += 16'667);
}

bool all_kept(const Logs& logs, uint32_t to) {
    if (logs.kept.size() != to) return false;
    for (uint32_t i = 0; i < to; ++i)
        if (logs.kept[i] != i + 1) return false;
    return true;
}

void test_order_and_batches() {
    Logs logs;
    HostChat c;
    uint64_t now = kSecond;
    {
        ChatArchive a(config(logs));
        run(a, c, now, 3);
        CHECK(a.state() == ChatArchive::State::kOn);  // opened before any line
        CHECK(logs.opened == 1);
        CHECK(logs.asked[0].body.find("\"title\":\"Veldin together\"") != std::string::npos);
        c.say("Daino", "ok sono dentro");
        c.say("Ania", "the wrench is gone after dying \"again\"");
        run(a, c, now, 2);
        CHECK(all_kept(logs, 2));
        CHECK(logs.texts[1] == "the wrench is gone after dying \"again\"");
        // more lines in a frame than the chat keeps: all of them reach the server, in batches, if update sees them
        for (int i = 0; i < 120; ++i) {
            c.say("Daino", "line " + std::to_string(i));
            a.update(c.lines, now += 1000);
        }
        run(a, c, now, 10);
        CHECK(all_kept(logs, 122));
        CHECK(a.stats().sent == 122 && a.stats().lost == 0);
    }
    CHECK(logs.closed);  // the destructor closed the log
}

void test_server_away_then_restarted() {
    Logs logs;
    HostChat c;
    uint64_t now = kSecond;
    ChatArchive a(config(logs));
    run(a, c, now, 2);
    c.say("Daino", "one");
    run(a, c, now, 2);
    CHECK(all_kept(logs, 1));

    logs.silent = true;  // no answer: the lines wait
    for (int i = 0; i < 5; ++i) c.say("Ania", "while away");
    run(a, c, now, 30);
    CHECK(logs.kept.size() == 1);
    CHECK(!a.problem().empty());

    logs.silent = false;
    logs.id.clear();  // and it came back with nothing: the log is gone
    run(a, c, now, 70 * 60);  // past the longest wait
    CHECK(logs.opened == 2);
    CHECK(all_kept(logs, 6));
    CHECK(a.problem().empty());
    CHECK(a.state() == ChatArchive::State::kOn);
}

void test_lines_always_refused() {  // a log opened, every line refused: asked again after a wait, not every frame
    Logs logs;
    logs.refuse_lines = true;
    HostChat c;
    uint64_t now = kSecond;
    ChatArchive a(config(logs));
    c.say("Daino", "one");
    run(a, c, now, 60 * 60);  // a minute
    CHECK(logs.asked.size() < 20);
    CHECK(logs.opened >= 2);
    logs.refuse_lines = false;
    run(a, c, now, 2 * 60 * 60);
    CHECK(all_kept(logs, 1));
}

void test_long_title() {  // cut at the server's limits, between two characters
    Logs logs;
    HostChat c;
    uint64_t now = kSecond;
    ChatArchiveConfig cfg = config(logs);
    cfg.title = std::string(47, 't') + "\xc3\xa8 mine";
    cfg.build = std::string(62, 'b') + "\xe2\x82\xac";
    cfg.mode = std::string(40, 'm');
    ChatArchive a(std::move(cfg));
    run(a, c, now, 3);
    Json j;
    CHECK(Json::parse(logs.asked[0].body, j));
    CHECK(j["title"].text() == std::string(47, 't'));
    CHECK(j["build"].text() == std::string(62, 'b'));
    CHECK(j["mode"].text() == std::string(32, 'm'));
}

void test_off() {
    Logs logs;
    logs.on = false;
    HostChat c;
    uint64_t now = kSecond;
    ChatArchive a(config(logs));
    run(a, c, now, 3);
    CHECK(a.state() == ChatArchive::State::kOff);
    CHECK(a.problem() == "this server keeps no chat");
    const size_t asked = logs.asked.size();
    c.say("Daino", "x");
    run(a, c, now, 600);
    CHECK(logs.asked.size() == asked);  // nothing more is sent

    Logs keyed;
    keyed.key = "tester";
    ChatArchive b(config(keyed));
    run(b, c, now, 3);
    CHECK(b.state() == ChatArchive::State::kOff);
    ChatArchiveConfig with = config(keyed);
    with.key = "tester";
    ChatArchive d(std::move(with));
    run(d, c, now, 3);
    CHECK(d.state() == ChatArchive::State::kOn);

    ChatArchiveConfig bad = config(logs);
    bad.server = "https://";
    ChatArchive e(std::move(bad));
    CHECK(e.state() == ChatArchive::State::kOff);
}

}  // namespace

int main() {
    test_order_and_batches();
    test_server_away_then_restarted();
    test_lines_always_refused();
    test_long_title();
    test_off();
    return finish("net_chat_archive");
}
