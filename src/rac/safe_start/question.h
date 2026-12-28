#pragma once
// rac/safe_start/question.h: "The game was not closed properly": start it as always, or in safe mode? The words (the crash message's five
// languages), the choice and the picture. No window here: ask_glfw.h's, or another library's, shows the pixels and passes the input on.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rac::safe_start {

enum class Answer {
    kNormal,
    kSafe,
    kLeft,  // the window was closed: the game does not start
};

class Question {
public:
    static constexpr int kWidth = 960, kHeight = 540;  // (the picture's shape; any size is drawn)

    // `language`: platform::system_language()'s. `renderer`: the one safe mode runs on ("OpenGL"), named in its description
    Question(const std::string& title, const std::string& language, const std::string& renderer);
    ~Question();

    Answer selected() const { return selected_; }
    // Up (below 0) is the first choice and down (above 0) the second, so that a key or a stick told twice does not go back; 0: the other one
    void move(int way) { selected_ = way < 0 || (way == 0 && selected_ == Answer::kSafe) ? Answer::kNormal : Answer::kSafe; }
    // The mouse moved to x, y of a w x h picture: a choice it comes onto is selected. One it rests on is not again, or the slightest
    // movement would undo what the keys chose
    void hover(double x, double y, int w, int h);
    // The mouse pressed there: the choice under it selected. False: none there
    bool point(double x, double y, int w, int h);
    // Pixels 0xAABBGGRR, rows from the top. True: drawn (false: the picture is still the one for this size)
    bool draw(int w, int h);
    const std::vector<uint32_t>& pixels() const { return pixels_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    Answer selected_ = Answer::kNormal, drawn_ = Answer::kLeft;
    int w_ = 0, h_ = 0, over_ = -1;  // (over_: the choice the mouse is on)
    std::vector<uint32_t> pixels_;
};

}  // namespace rac::safe_start
