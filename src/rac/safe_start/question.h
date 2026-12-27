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
    void move() { selected_ = selected_ == Answer::kNormal ? Answer::kSafe : Answer::kNormal; }  // (up or down: there are two)
    // The mouse at x, y of a w x h picture: the choice under it selected. False: none there
    bool point(double x, double y, int w, int h);
    // Pixels 0xAABBGGRR, rows from the top. True: drawn (false: the picture is still the one for this size)
    bool draw(int w, int h);
    const std::vector<uint32_t>& pixels() const { return pixels_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    Answer selected_ = Answer::kNormal, drawn_ = Answer::kLeft;
    int w_ = 0, h_ = 0;
    std::vector<uint32_t> pixels_;
};

}  // namespace rac::safe_start
