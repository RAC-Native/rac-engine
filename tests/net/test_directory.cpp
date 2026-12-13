// net_directory: the network directory's client (rac/net/directory.h) against a scripted server, and the JSON under it.
#include <rac/net/directory.h>
#include <rac/net/json.h>

#include <deque>
#include <map>
#include <string>

#include "check.h"

using namespace rac::net;

namespace {
constexpr uint64_t kSecond = 1'000'000;

const std::string kInfo = R"({"service":"rac-native-network","api":[1],"version":"1","name":"Test","message":"hello",)"
                          R"("relay":"relay.example.org:47110","heartbeat_s":15,"expiry_s":45})";

// answers what the test tells it to, and remembers what it was asked
class FakeServer final : public HttpClient {
public:
    struct Script {
        std::map<std::string, std::pair<int, std::string>> answers;  // "GET /v1/info" -> status, body
        std::vector<HttpRequest> asked;
        bool silent = false;
        size_t count(const std::string& what) const {
            size_t n = 0;
            for (const HttpRequest& r : asked) n += key(r) == what;
            return n;
        }
        const HttpRequest& last() const { return asked.back(); }
    };
    static std::string key(const HttpRequest& r) { return r.method + " " + r.url.substr(r.url.find('/', 8)); }

    explicit FakeServer(Script& s) : script_(s) {}
    uint64_t send(HttpRequest r) override {
        HttpResponse a;
        a.id = ++id_;
        const auto found = script_.answers.find(key(r));
        if (script_.silent) a.error = "no route";
        else if (found == script_.answers.end()) a.status = 404;
        else a.status = found->second.first, a.body = found->second.second;
        script_.asked.push_back(std::move(r));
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
    Script& script_;
    std::deque<HttpResponse> answers_;
    uint64_t id_ = 0;
};

DirectoryConfig config(FakeServer::Script& s) {
    DirectoryConfig c;
    c.hello.game_id = 2;
    c.hello.build = "test";
    c.hello.capabilities = {{"engine.lockstep", 1, true}, {"sim:abc", 1, true}};
    c.server = "rac.example.org";
    c.http = std::make_unique<FakeServer>(s);
    return c;
}

const std::string kKey = "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8";  // the bytes 0 to 31
std::string game(const std::string& id, const std::string& more) {
    return R"({"id":")" + id + R"(","game_id":2,"sim":"abc","protocol_major":1,"name":"N","players":1,"max_players":4,"state":"lobby",)"
           R"("password":false,"drop_in":false,"age_s":3,"key":")" + kKey + '"' + more + "}";
}
const std::string kCode = R"(,"join":{"code":"K7QM-2XA"})";

void test_json() {
    Json j;
    CHECK(Json::parse(R"( {"a":[1,-2.5e1,true,false,null,"x\n\u00e8\ud83d\ude00\/"],"b":{"c":{}}} )", j));
    CHECK(j["a"].items.size() == 6);
    CHECK(j["a"].items[0].whole(10) == 1 && j["a"].items[1].number == -25 && j["a"].items[1].whole(10) == 0);
    CHECK(j["a"].items[2].flag() && !j["a"].items[3].flag() && j["a"].items[3].kind == Json::Kind::kBool);
    CHECK(j["a"].items[5].text() == "x\n\xc3\xa8\xf0\x9f\x98\x80/");
    CHECK(j["b"]["c"].kind == Json::Kind::kObject && j["none"]["deeper"].kind == Json::Kind::kNull);
    for (const char* bad : {"", "{", "[1,]", "[1 2]", "{\"a\"}", "{a:1}", "\"a", "\"\\x\"", "\"\\ud800\"", "\"\\udc00\"", "\"\\u12\"", "nul",
                            "inf", "nan", "-", "-inf", "1 1", "[1]]", "\"a\nb\""})
        CHECK(!Json::parse(bad, j));
    CHECK(!Json::parse(std::string(100'000, '['), j));
    std::string many = "[0";
    for (int i = 0; i < 100'000; ++i) many += ",0";
    CHECK(!Json::parse(many + "]", j));
    const std::string whole = R"({"a":[1,{"b":"\u0041"}],"c":true})";
    for (size_t n = 0; n < whole.size(); ++n) CHECK(!Json::parse(whole.substr(0, n), j));
    CHECK(Json::parse("[1.5,300,1e300]", j) && j.items[0].whole(9) == 0 && j.items[1].whole(255) == 0 && j.items[2].whole(UINT64_MAX) == 0);
    const std::string hard = "q\"b\\n\n\x01\xc3\xa8";
    CHECK(Json::parse(json_quote(hard), j) && j.text() == hard);
}

void test_address() {
    DirectoryAddress a;
    CHECK(parse_directory_address(" rac.example.org ", a) && a.url == "https://rac.example.org" && a.pin.empty());
    CHECK(parse_directory_address("https://rac.example.org:8443/", a) && a.url == "https://rac.example.org:8443");
    const std::string pin(43, 'A');
    CHECK(parse_directory_address("https://203.0.113.5:8470#sha256=" + pin, a) && a.url == "https://203.0.113.5:8470" && a.pin == pin);
    CHECK(parse_directory_address("[2001:db8::1]:8470", a) && a.url == "https://[2001:db8::1]:8470");
    for (const std::string& bad : {std::string(), std::string("http://rac.example.org"), std::string("a b"), std::string("host/path"),
                                   std::string("user@host"), std::string("host?x"), std::string("host#sha256=short"),
                                   "host#" + pin, "host#sha256=" + std::string(42, 'A') + "!", std::string(300, 'a')})
        CHECK(!parse_directory_address(bad, a));
}

void test_browse() {
    FakeServer::Script s;
    s.silent = true;
    Directory net(config(s));
    uint64_t now = kSecond;
    net.update(now);
    net.update(now);
    CHECK(net.state() == Directory::State::kConnecting && net.problem() == "no route" && s.asked.size() == 1);
    s.silent = false;
    s.answers["GET /v1/info"] = {200, "<html>"};
    net.update(now += 5 * kSecond);
    net.update(now);
    CHECK(net.problem() == "this is not a RAC Native Network server");
    s.answers["GET /v1/info"] = {200, kInfo};
    net.update(now += 10 * kSecond);
    net.update(now);
    CHECK(net.state() == Directory::State::kReady && net.problem().empty() && net.name() == "Test" && net.relay() == "relay.example.org:47110");

    const std::string list = "GET /v1/games/2/lobbies";
    s.answers[list] = {200, R"({"total":9,"lobbies":[)" + game("a", kCode) + "," +
                                game("b", R"(,"join":{"address":"203.0.113.5:47100"})") + "," +
                                game("elsewhere", R"(,"join":{"code":"K7QM-2XA@evil.example"})") + "," +
                                game("no-join", "") + "," + game("low-port", R"(,"join":{"address":"203.0.113.5:53"})") + "," +
                                game("loop", R"(,"join":{"address":"loop:3"})") + "," +
                                game("keyed", R"(,"join":{"code":"K7QM-2XA#)" + kKey + "\"}") + "," +
                                R"({"id":"no-key","game_id":2,"sim":"abc","protocol_major":1,"name":"N","join":{"code":"K7QM-2XA"}}]})"};
    CHECK(s.count(list) == 0);  // not browsing
    net.browse(true);
    net.update(now);
    const uint64_t before = net.revision();
    net.update(now);
    CHECK(net.revision() != before);
    CHECK(net.games().size() == 2);  // the others cannot be joined, or lead elsewhere
    CHECK(net.games()[0].id == "a" && net.games()[0].joinable() && net.join_code(net.games()[0]) == "K7QM-2XA@relay.example.org:47110#" + kKey);
    CHECK(net.games()[1].key[31] == 31);
    CHECK(net.games()[1].address.to_string() == "203.0.113.5:47100" && net.join_code(net.games()[1]).empty());

    std::string foreign = game("x", kCode);
    foreign.replace(foreign.find("\"game_id\":2"), 11, "\"game_id\":1");
    std::string other_sim = game("y", kCode);
    other_sim.replace(other_sim.find("abc"), 3, "def");
    s.answers[list] = {200, "{\"lobbies\":[" + foreign + "," + other_sim + "," + game("z", kCode + R"(,"extra":{"k":"v"})") + "]}"};
    net.update(now += 5 * kSecond);
    net.update(now);
    CHECK(net.games().size() == 2);  // never another game's
    CHECK(net.games()[0].id == "y" && !net.games()[0].compatible && !net.games()[0].joinable());
    CHECK(net.games()[1].extra.size() == 1 && net.games()[1].extra[0].second == "v");

    // a failure keeps the last list and says so
    s.answers[list] = {503, R"({"error":{"code":"full","message":"busy"}})"};
    net.update(now += 5 * kSecond);
    net.update(now);
    CHECK(net.games().size() == 2 && net.problem() == "busy");
    net.browse(false);
    CHECK(net.games().empty());
    const size_t asked = s.asked.size();
    net.update(now += 60 * kSecond);
    CHECK(s.asked.size() == asked);
}

void test_unusable() {
    FakeServer::Script s;
    DirectoryConfig c = config(s);
    c.server = "http://rac.example.org";
    CHECK(Directory(std::move(c)).state() == Directory::State::kUnusable);
    c = config(s);
    c.hello.capabilities.clear();
    CHECK(Directory(std::move(c)).state() == Directory::State::kUnusable);
    CHECK(s.asked.empty());
    s.answers["GET /v1/info"] = {200, R"({"service":"rac-native-network","api":[2]})"};
    Directory net(config(s));
    net.update(1);
    net.update(1);
    CHECK(net.state() == Directory::State::kUnusable);
}

void test_publish() {
    FakeServer::Script s;
    s.answers["GET /v1/info"] = {200, kInfo};
    const std::string create = "POST /v1/games/2/lobbies", change = "PATCH /v1/games/2/lobbies/id1", remove = "DELETE /v1/games/2/lobbies/id1";
    s.answers[create] = {201, R"({"token":"secret","lobby":{"id":"id1"}})"};
    s.answers[change] = {200, "{}"};
    s.answers[remove] = {204, ""};
    uint64_t now = kSecond;
    {
        Directory net(config(s));
        auto step = [&](uint64_t seconds) {
            now += seconds * kSecond;
            net.update(now);
            net.update(now);
        };
        step(0);
        DirectoryEntry e;
        e.name = "  Maktar\n \xe2\x80\xae night \xc3\xa8\xf0\x9f\x98\x80\xe9 \xc0\xaf\xed\xa0\x80\xf0\x9f ";  // and bytes that are not UTF-8
        e.mode = "coop";
        e.extra = {{"difficulty", "hard"}};
        net.publish(e);
        step(1);
        CHECK(s.count(create) == 0 && net.publish_problem().empty());  // no code yet: the relay has not answered

        e.code = "K7QM-2XA@elsewhere.example";
        net.publish(e);
        step(1);
        CHECK(s.count(create) == 0 && !net.publish_problem().empty());
        e.code = "K7QM-2XA";  // which relay?
        net.publish(e);
        step(1);
        CHECK(s.count(create) == 0 && !net.publish_problem().empty());

        e.code = "K7QM-2XA@relay.example.org";  // not a full one: no key
        net.publish(e);
        step(1);
        CHECK(s.count(create) == 0 && net.publish_problem().find("key") != std::string::npos);

        e.code = "K7QM-2XA@relay.example.org#" + kKey;  // its port is the default one
        net.publish(e);
        step(1);
        CHECK(s.count(create) == 1 && net.published() && net.publish_problem().empty());
        Json sent;
        CHECK(Json::parse(s.last().body, sent));
        CHECK(sent["name"].text() == "Maktar  night \xc3\xa8\xf0\x9f\x98\x80" && sent["code"].text() == "K7QM-2XA" && sent["sim"].text() == "abc" && sent["key"].text() == kKey);
        CHECK(sent["protocol_major"].whole(9) == 1 && sent["extra"]["difficulty"].text() == "hard" && sent["state"].text() == "lobby");

        step(14);
        CHECK(s.count(change) == 0);
        step(1);
        CHECK(s.count(change) == 1 && s.last().bearer == "secret");  // the heartbeat
        e.players = 2;
        net.publish(e);
        step(0);
        CHECK(s.count(change) == 1);  // a change waits a second since the last request
        step(1);
        CHECK(s.count(change) == 2 && s.last().body.find("\"players\":2") != std::string::npos);
        net.publish(e);
        step(1);
        CHECK(s.count(change) == 2);  // nothing changed

        // a lost update is sent again
        s.silent = true;
        e.playing = true;
        net.publish(e);
        step(1);
        CHECK(s.count(change) == 3 && !net.publish_problem().empty() && net.published());
        s.silent = false;
        step(5);
        CHECK(s.count(change) == 4 && s.last().body.find("\"playing\"") != std::string::npos && net.publish_problem().empty());

        // the server restarted: listed again
        s.answers[change] = {404, ""};
        step(15);
        CHECK(!net.published());
        s.answers[change] = {200, "{}"};
        step(0);
        CHECK(s.count(create) == 2 && net.published());

        // a new code: off the list, and on it again
        e.code = "0000-001@relay.example.org:47110#" + kKey;
        net.publish(e);
        step(0);
        step(0);
        CHECK(s.count(remove) == 1 && s.count(create) == 3 && net.published());

        net.unpublish();
        step(0);
        CHECK(s.count(remove) == 2 && !net.published());
        step(60);
        CHECK(s.last().method == "DELETE");

        // refused as it is: not repeated until it changes
        s.answers[create] = {400, R"({"error":{"code":"invalid","message":"name: required"}})"};
        e.name = "";
        net.publish(e);
        step(0);
        CHECK(s.count(create) == 4 && net.publish_problem() == "name: required");
        step(300);
        CHECK(s.count(create) == 4);
        s.answers[create] = {201, R"({"token":"secret","lobby":{"id":"../x"}})"};
        e.name = "a";
        net.publish(e);
        step(60);
        CHECK(s.count(create) == 5 && !net.published());  // an id that is not one
        s.answers[create] = {201, R"({"token":"secret","lobby":{"id":"id1"}})"};
        e.name = "b";
        net.publish(e);
        step(60);
        CHECK(net.published());
    }
    CHECK(FakeServer::key(s.last()) == remove);  // leaving takes it off
}
}  // namespace

int main() {
    test_json();
    test_address();
    test_browse();
    test_unusable();
    test_publish();
    return finish("net_directory");
}
