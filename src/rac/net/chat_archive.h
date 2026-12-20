#pragma once
// rac/net/chat_archive.h - a copy of the session's chat kept on a RAC Native Network server (its docs/protocol.md, "Chat
// logs"), for testers: what was said during a game is not lost. Optional and the host's choice; the chat itself does not
// change (chat.h): it still goes through the session, encrypted between the players. Only the host sends, the lines as it
// numbered them, so each line is kept once and in order whoever wrote it.
//
// The game must tell every player the chat is kept before the first line goes (the lobby shows it; a line in the chat).
// Whoever runs the server can read what is kept; nobody else can.
//
//   ChatArchive archive({.game_id = RAC_GAME_ID, .server = settings.server, .title = lobby_name, .build = build, .mode = "coop"});
//   each frame, on the host:  archive.update(chat.lines(), now);
//   when the game ends:       archive.reset()  (or let it go: its destructor closes the log)
//
// A server that keeps no chat (an older one, or its operator chose not to) makes state() kOff, and nothing more is sent.
// A line the server could not take yet (no answer, a restart) is sent again; one that is already kept is not kept twice.
#include <cstdint>
#include <deque>
#include <memory>
#include <string>

#include "chat.h"
#include "directory.h"
#include "https.h"

namespace rac::net {

struct ChatArchiveConfig {
    uint32_t game_id = 0;                    // the engine's RAC_GAME_ID: each game's logs are apart
    std::string server = kDefaultDirectory;  // as the player typed it (directory.h)
    std::string key;                         // the server's chat key, when it asks for one (its /v1/info chat_log.key)
    std::string title, build, mode;          // what the operator sees: 48, 64 and 32 bytes
    std::unique_ptr<HttpClient> http;        // none: open_https()
};

struct ChatArchiveStats {
    uint64_t sent = 0;     // lines the server has
    uint64_t lost = 0;     // lines given up on (too many waiting while the server did not answer)
    uint64_t opened = 0;   // logs opened: more than one after a server restart or a full log
};

class ChatArchive {
public:
    explicit ChatArchive(ChatArchiveConfig config);
    ~ChatArchive();  // closes the log (the request gets up to a second, as https.h's destructor gives it)
    ChatArchive(const ChatArchive&) = delete;
    ChatArchive& operator=(const ChatArchive&) = delete;

    enum class State { kOpening, kOn, kOff };  // kOff: for good, problem() says why
    State state() const { return state_; }
    const std::string& problem() const { return problem_; }  // the latest failure, empty once it is over
    const ChatArchiveStats& stats() const { return stats_; }

    // The host's lines (Chat::lines()): those not seen yet are sent. Call it every frame; it never waits.
    void update(const std::deque<ChatLine>& lines, uint64_t now_us);

    static constexpr size_t kMaxWaiting = 2000;  // lines kept here while the server does not answer
    static constexpr size_t kBatch = 50;         // lines in one request

private:
    enum class Ask : uint8_t { kNothing, kOpen, kLines };
    void off(std::string why);
    void on_answer(const HttpResponse& r, uint64_t now);

    ChatArchiveConfig config_;
    DirectoryAddress server_;
    State state_ = State::kOpening;
    std::string problem_;
    ChatArchiveStats stats_;

    std::string id_, token_;
    std::deque<ChatLine> waiting_;  // seen, not yet kept by the server
    uint32_t seen_ = 0;             // the highest host number taken from the chat
    size_t in_flight_ = 0;          // lines of waiting_ in the request on its way
    uint64_t asked_ = 0, next_ = 0;
    Ask ask_ = Ask::kNothing;
    int failures_ = 0;
};

}  // namespace rac::net
