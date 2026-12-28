#pragma once
// rac/net/ask_limit.h - a host's answers to a member's "send me all of it" (Chat, Presence): the first at once, then one a
// second. An ask that comes earlier waits for its second, however many there were.
#include <cstdint>
#include <map>

namespace rac::net {

class AskLimit {
public:
    static constexpr uint64_t kEveryUs = 1'000'000;

    // a member asks: true: answer it now. false: due() gives it when its time comes
    bool ask(uint8_t member, uint64_t now) {
        const auto [it, first] = asks_.try_emplace(member, Ask{now, false});
        if (first) return true;
        if (now - it->second.answered < kEveryUs) {
            it->second.waiting = true;
            return false;
        }
        it->second = {now, false};
        return true;
    }
    template <class Answer>
    void due(uint64_t now, Answer answer) {
        for (auto& [member, a] : asks_)
            if (a.waiting && now - a.answered >= kEveryUs) {
                a = {now, false};
                answer(member);
            }
    }
    void left(uint8_t member) { asks_.erase(member); }  // (its number may be given again)

private:
    struct Ask {
        uint64_t answered;
        bool waiting;
    };
    std::map<uint8_t, Ask> asks_;
};

}  // namespace rac::net
