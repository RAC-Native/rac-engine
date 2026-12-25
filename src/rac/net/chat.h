#pragma once
// rac/net/chat.h - a text chat between a session's members (docs/net-game.md section 2b): the messages, and what a game shows of
// them (the field being typed, the fading), with no drawing.
//
// Over the session there is, through its host, as the rest of the game's traffic (encrypted with it; no server has a part in it):
//   - a member says a line (say()): a guest's goes to the host, which numbers it, writes its sender's name and sends it to every
//     member, the sender too; so everyone has the same lines in the same order, and a line shown was sent;
//   - the host keeps the last kChatKept lines in memory and gives them to a member that joins later (asked for at that member's
//     first update()). Nothing is written to a file: the lines go with the session.
//   - a text is at most kMaxChatText bytes of UTF-8 in one line; what comes is made so whoever sent it (chat_text). A member
//     that sends more than a few lines a second has the rest dropped by the host.
// Behind the capability engine.chat, not required: a member without it is not sent anything. A message may grow: a reader takes
// what it knows and leaves the rest.
//
//   cfg.hello.capabilities: {kCapabilityChat, 1, false}
//   Chat chat(session);   ChatBox box;
//   each frame, with the session's events:  if (chat.on_event(e)) continue;   chat.update(now);
//   with the keys of the frame:  box.keys(keys, count, held, may_open);   on a typed character: box.type(c), Enter: chat.say(box.take())
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include "ask_limit.h"
#include "session.h"

namespace rac::net {

inline constexpr size_t kMaxChatText = 160;
inline constexpr size_t kChatKept = 20;

struct ChatLine {
    uint32_t number = 0;  // the host's, from 1
    uint8_t member = kNoMember;
    std::string name;     // the sender's, as it was then
    std::string text;
    uint64_t at = 0;      // when this machine got it (update's clock, microseconds)
};

struct ChatStats {
    uint64_t said = 0;     // this machine's lines sent
    uint64_t dropped = 0;  // the host's: lines of a member that sends too many
    uint64_t refused = 0;  // malformed messages, or from a member with no right to send them
};

// a text as a line may carry it: valid UTF-8 only, no control characters, no spaces at its ends, at most `max` bytes (whole characters)
std::string chat_text(std::string_view text, size_t max = kMaxChatText);

class Chat {
public:
    explicit Chat(Session& session);

    bool say(std::string_view text);                             // false: nothing to say, or it could not be sent
    const std::deque<ChatLine>& lines() const { return lines_; }  // the last kChatKept, the oldest first
    bool on_event(const SessionEvent& e);                        // true when it was the chat's own
    void update(uint64_t now_us);                                // each frame
    const ChatStats& stats() const { return stats_; }

private:
    void host_take(uint8_t member, std::string_view text);
    void add(ChatLine line);
    void send_line(uint8_t to, const ChatLine& line);
    void send_lines(uint8_t to);

    struct Rate {
        uint8_t member;
        uint32_t left;      // lines it may send now
        uint64_t given_at;  // when the last one was given back
    };
    Session& session_;
    std::deque<ChatLine> lines_;
    std::vector<Rate> rates_;
    AskLimit asks_;     // the host's: who asked for the lines kept
    uint64_t now_ = 0;
    bool asked_ = false;
    ChatStats stats_;
};

// What is on the screen: the field, and how visible the lines are. One for the game, kept from session to session.
class ChatBox {
public:
    static constexpr uint64_t kShownUs = 8'000'000, kFadeUs = 1'000'000;

    void open();
    void close();  // the text lost
    bool typing() const { return typing_; }
    void type(uint32_t codepoint, bool repeat = false);  // (repeat: the key is held; the one that opened the field writes nothing)
    void paste(std::string_view text);
    void erase();  // the last character
    std::string take();  // the text, the field closed
    const std::string& text() const { return text_; }

    // The keyboard's keys at a game frame, before the game reads them. `chat_held`: the chat's key is down; pressed, with
    // `may_open`, it opens the field. While the field is open every key is cleared (it writes: the hero does not move); once it
    // closes, the keys still down stay cleared until let go (Enter would open the pause menu).
    void keys(bool* keys, size_t count, bool chat_held, bool may_open);

    void shown(uint64_t now_us) { shown_at_ = now_us, ever_ = true; }  // something to see: a line came
    float visible(uint64_t now_us) const;                             // 0 nothing .. 1; 1 while typing

private:
    bool typing_ = false, held_ = false, ever_ = false;
    bool opening_ = false;   // the key that opened the field not let go yet
    bool letting_go_ = false;  // just closed: the keys down now are to be let go
    std::vector<bool> eaten_;
    std::string text_;
    uint64_t shown_at_ = 0;
};

}  // namespace rac::net
