#include <rac/safe_start/kept_file.h>

#include <algorithm>
#include <utility>

namespace rac::safe_start {
namespace {

using Lines = std::vector<std::pair<std::string, std::string>>;  // (the key, the whole line)

Lines lines(const std::string& text) {
    Lines all;
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        std::string line = text.substr(at, end - at);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        all.emplace_back(line.substr(0, line.find(' ')), line);
        at = end + 1;
    }
    return all;
}
const std::string* find(const Lines& in, const std::string& key) {
    const auto it = std::find_if(in.begin(), in.end(), [&key](const auto& l) { return l.first == key; });
    return it != in.end() ? &it->second : nullptr;
}

}  // namespace

void KeptFile::begin(const std::string& text, std::vector<std::string> never) {
    start_ = text;
    never_ = {std::make_move_iterator(never.begin()), std::make_move_iterator(never.end())};
    changed_.clear();
}

std::string KeptFile::merge(const std::string& file, const std::string& now) {
    const Lines was = lines(start_), is = lines(now);
    for (const Lines* side : {&was, &is})
        for (const auto& [key, line] : *side) {
            const std::string *a = find(was, key), *b = find(is, key);
            if (!key.empty() && !never_.contains(key) && (a == nullptr || b == nullptr || *a != *b)) changed_.insert(key);
        }
    std::string out;
    std::set<std::string> put;
    for (const auto& [key, line] : lines(file)) {
        if (!changed_.contains(key)) out += line + "\n";
        else if (const std::string* l = find(is, key); l != nullptr && put.insert(key).second) out += *l + "\n";
    }
    for (const auto& [key, line] : is)
        if (changed_.contains(key) && put.insert(key).second) out += line + "\n";
    return out;
}

}  // namespace rac::safe_start
