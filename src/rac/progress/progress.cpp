// See progress.h.
#include <rac/progress/progress.h>

#include <rac/platform/platform.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace rac::progress {
namespace {

constexpr double kWriteEvery = 60.0;  // seconds
constexpr double kLongestFrame = 0.25;

using Clock = std::chrono::steady_clock;

void write_file(const std::filesystem::path& path, const std::string& text) {
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    platform::write_file_replace(path, text);  // (a failure: the launcher keeps the old one)
}

// The file's writer: one thread, started at the first write, that writes the last text handed to it (a text not yet written
// when the next comes is dropped: the file holds the latest). A slow disk or a scanner never holds the game's thread.
class Writer {
public:
    explicit Writer(std::filesystem::path path) : path_(std::move(path)) {}
    ~Writer() {
        {
            std::lock_guard<std::mutex> lk(m_);
            stop_ = true;
        }
        cv_.notify_all();
        if (thread_.joinable()) thread_.join();
    }
    void post(std::string text) {
        std::lock_guard<std::mutex> lk(m_);
        text_ = std::move(text);
        pending_ = true;
        if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
        cv_.notify_all();
    }
    void wait() {  // the last text on the disk
        std::unique_lock<std::mutex> lk(m_);
        cv_.wait(lk, [this] { return !pending_ && !busy_; });
    }

private:
    void run() {
        std::unique_lock<std::mutex> lk(m_);
        for (;;) {
            cv_.wait(lk, [this] { return pending_ || stop_; });
            if (!pending_) return;
            const std::string text = std::move(text_);
            pending_ = false;
            busy_ = true;
            lk.unlock();
            write_file(path_, text);
            lk.lock();
            busy_ = false;
            cv_.notify_all();
        }
    }
    const std::filesystem::path path_;
    std::mutex m_;
    std::condition_variable cv_;
    std::string text_;
    bool pending_ = false, busy_ = false, stop_ = false;
    std::thread thread_;
};

}  // namespace

struct Progress::State {
    explicit State(Config c) : config(std::move(c)), writer(config.path) {}

    Config config;
    Writer writer;
    bool title = true;  // the title ran last
    int level = -1;     // the last one played
    int planet = -1;    // the last one played with a planet
    std::vector<std::string> visited;
    double played = 0.0;  // seconds in levels
    double unwritten = 0.0;
    Clock::time_point last{};

    bool has(const std::string& id) const { return std::find(visited.begin(), visited.end(), id) != visited.end(); }

    // The two values kept from the last run (the file is the one write() makes).
    void load() {
        std::FILE* f = platform::open_file(config.path, "rb");
        if (f == nullptr) return;
        std::string s;
        char buf[4096];
        for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) s.append(buf, n);
        std::fclose(f);
        if (const std::size_t v = s.find("\"visited\""); v != std::string::npos) {
            const std::size_t open = s.find('[', v), close = s.find(']', v);
            for (std::size_t i = open; open != std::string::npos && close != std::string::npos && i < close;) {
                const std::size_t a = s.find('"', i + 1);
                if (a == std::string::npos || a > close) break;
                const std::size_t b = s.find('"', a + 1);
                if (b == std::string::npos || b > close) break;
                const std::string id = s.substr(a + 1, b - a - 1);
                if (!id.empty() && !has(id)) visited.push_back(id);
                i = b;
            }
        }
        if (const std::size_t t = s.find("\"playtime_s\""); t != std::string::npos)
            if (const std::size_t c = s.find(':', t); c != std::string::npos) {
                const double v = std::strtod(s.c_str() + c + 1, nullptr);
                if (v > 0.0 && v < 1e9) played = v;  // (a damaged file: from zero)
            }
    }

    int percent() const {
        std::vector<std::string> counted;  // each planet once, whatever its levels
        std::size_t reached = 0;
        for (const Planet& p : config.levels) {
            if (p.id == nullptr || !p.counted || std::find(counted.begin(), counted.end(), p.id) != counted.end()) continue;
            counted.emplace_back(p.id);
            if (has(p.id)) ++reached;
        }
        return counted.empty() ? 0 : static_cast<int>(reached * 100 / counted.size());
    }

    std::string text() const {
        std::string s = "{";
        if (planet >= 0) {
            const Planet& p = config.levels[static_cast<std::size_t>(planet)];
            s += "\"planet\": \"" + std::string(p.id) + "\", \"planet_name\": \"" + (p.name != nullptr ? p.name : p.id) +
                 "\", \"level\": " + std::to_string(level) + ", ";
        }
        s += "\"visited\": [";
        for (std::size_t i = 0; i < visited.size(); ++i) s += (i != 0 ? ", \"" : "\"") + visited[i] + "\"";
        s += "], \"percent\": " + std::to_string(percent()) + ", \"playtime_s\": " + std::to_string(static_cast<long long>(played));
        char when[32];
        const std::time_t now = std::time(nullptr);
        std::tm utc{};
#ifdef _WIN32
        gmtime_s(&utc, &now);
#else
        gmtime_r(&now, &utc);
#endif
        std::strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%SZ", &utc);
        return s + ", \"updated\": \"" + when + "\"}\n";
    }

    void write() {
        unwritten = 0.0;
        if (config.threaded) writer.post(text());
        else write_file(config.path, text());
    }
};

Progress::Progress(Config config) : s_(std::make_unique<State>(std::move(config))) { s_->load(); }
Progress::~Progress() { finish(); }

void Progress::finish() {
    if (s_->level >= 0 && s_->unwritten > 0.0) s_->write();
    s_->writer.wait();
}

void Progress::restart() {
    s_->visited.clear();
    s_->played = 0.0;
    s_->unwritten = 0.0;
    s_->level = s_->planet = -1;
}

void Progress::frame(int level, bool title) {
    const Clock::time_point now = Clock::now();
    const double dt = s_->last == Clock::time_point{} ? 0.0 : std::chrono::duration<double>(now - s_->last).count();
    s_->last = now;
    frame(level, title, dt);
}

void Progress::frame(int level, bool title, double seconds) {
    State& s = *s_;
    if (title) {
        s.title = true;
        return;
    }
    if (level < 0 || static_cast<std::size_t>(level) >= s.config.levels.size()) return;
    if (level != s.level || s.title) {
        if (s.title && level == s.config.first_level) restart();  // (a new game)
        s.title = false;
        s.level = level;
        if (const char* id = s.config.levels[static_cast<std::size_t>(level)].id; id != nullptr) {
            s.planet = level;
            if (!s.has(id)) s.visited.emplace_back(id);
        }
        s.write();
    }
    const double step = std::clamp(seconds, 0.0, kLongestFrame);
    s.played += step;
    s.unwritten += step;
    if (s.unwritten >= kWriteEvery) s.write();
}

}  // namespace rac::progress
