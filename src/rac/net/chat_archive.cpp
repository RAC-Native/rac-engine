// rac::net's copy of the chat on a network server (chat_archive.h).
#include "chat_archive.h"

#include <algorithm>

#include "json.h"

namespace rac::net {

namespace {
uint64_t backoff_us(int failures) { return std::min<uint64_t>(60, uint64_t{2} << std::min(failures - 1, 5)) * 1'000'000; }
}  // namespace

ChatArchive::ChatArchive(ChatArchiveConfig config) : config_(std::move(config)) {
    if (!parse_directory_address(config_.server, server_)) {
        off("not a server address");
        return;
    }
    if (!config_.http) {
        std::string error;
        config_.http = open_https(&error);
        if (!config_.http) off(error.empty() ? "no HTTPS on this system" : error);
    }
}

ChatArchive::~ChatArchive() {
    if (config_.http && !id_.empty())
        config_.http->send({"DELETE", server_.url + "/v1/games/" + std::to_string(config_.game_id) + "/chats/" + id_, server_.pin, token_, {}});
}

void ChatArchive::off(std::string why) {
    state_ = State::kOff;
    problem_ = std::move(why);
    waiting_.clear();
    in_flight_ = 0;
}

void ChatArchive::update(const std::deque<ChatLine>& lines, uint64_t now) {
    if (state_ == State::kOff) return;
    for (const ChatLine& l : lines) {
        if (l.number <= seen_) continue;
        seen_ = l.number;
        if (waiting_.size() >= kMaxWaiting) {  // the oldest that is not on its way gives its place
            const auto oldest = waiting_.begin() + static_cast<std::ptrdiff_t>(in_flight_);
            if (oldest == waiting_.end()) continue;
            waiting_.erase(oldest);
            ++stats_.lost;
        }
        waiting_.push_back(l);
    }

    HttpResponse r;
    while (config_.http->poll(r))
        if (r.id == asked_) on_answer(r, now);
    if (state_ == State::kOff || asked_ || now < next_) return;

    const std::string chats = "/v1/games/" + std::to_string(config_.game_id) + "/chats";
    if (id_.empty()) {
        // opened at once, before any line: the operator sees the game start. (Cut between two characters: half a one becomes
        // three bytes in the server's reader, over its limit, and a refused title turns the copy off)
        std::string body = "{\"title\":" + json_quote(chat_text(config_.title, 48)) + ",\"build\":" + json_quote(chat_text(config_.build, 64)) +
                           ",\"mode\":" + json_quote(chat_text(config_.mode, 32)) + "}";
        asked_ = config_.http->send({"POST", server_.url + chats, server_.pin, config_.key, std::move(body)});
        ask_ = Ask::kOpen;
        return;
    }
    if (waiting_.empty()) return;
    in_flight_ = std::min(waiting_.size(), kBatch);
    std::string body = "{\"lines\":[";
    for (size_t i = 0; i < in_flight_; ++i) {
        const ChatLine& l = waiting_[i];
        if (i) body += ',';
        body += "{\"n\":" + std::to_string(l.number) + ",\"member\":" + std::to_string(l.member == kNoMember ? 0 : l.member) +
                ",\"name\":" + json_quote(l.name) + ",\"text\":" + json_quote(l.text) + "}";
    }
    body += "]}";
    asked_ = config_.http->send({"POST", server_.url + chats + "/" + id_ + "/lines", server_.pin, token_, std::move(body)});
    ask_ = Ask::kLines;
}

void ChatArchive::on_answer(const HttpResponse& r, uint64_t now) {
    const Ask ask = ask_;
    const size_t sent = in_flight_;
    asked_ = 0, ask_ = Ask::kNothing, in_flight_ = 0;
    Json j;
    Json::parse(r.body, j);
    const std::string_view code = j["error"]["code"].text();

    if (r.status == 201 && ask == Ask::kOpen && !j["id"].text().empty() && !j["token"].text().empty()) {
        id_ = std::string(j["id"].text()), token_ = std::string(j["token"].text());
        state_ = State::kOn, problem_.clear();  // (failures_ kept: a log that opens but never takes lines still waits longer)
        ++stats_.opened;
        return;
    }
    if (r.status == 200 && ask == Ask::kLines) {
        waiting_.erase(waiting_.begin(), waiting_.begin() + static_cast<std::ptrdiff_t>(sent));
        stats_.sent += sent;
        problem_.clear(), failures_ = 0;
        return;
    }
    if (ask == Ask::kOpen && (r.status == 404 || r.status == 403 || r.status == 400)) {
        off(r.status == 404 ? "this server keeps no chat" : r.status == 403 ? "this server wants a chat key" : "refused: " + std::string(j["error"]["message"].text()));
        return;
    }
    if (ask == Ask::kLines && (r.status == 404 || r.status == 413 || r.status == 403)) {  // closed, restarted or full: a new log, the lines again
        id_.clear(), token_.clear();
        state_ = State::kOpening;
        problem_ = code.empty() ? "the log was closed" : std::string(code);
        next_ = now + backoff_us(++failures_);  // (a server that opens logs and refuses every line: not asked again at once)
        return;
    }
    if (ask == Ask::kLines && r.status == 400) {  // these lines will never be taken: drop them, not the rest
        waiting_.erase(waiting_.begin(), waiting_.begin() + static_cast<std::ptrdiff_t>(sent));
        stats_.lost += sent;
        problem_ = "refused: " + std::string(j["error"]["message"].text());
        return;
    }
    ++failures_;
    problem_ = r.status ? "HTTP " + std::to_string(r.status) : r.error;
    next_ = now + backoff_us(failures_);
}

}  // namespace rac::net
