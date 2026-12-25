// rac/vk/gpu_name.h - the names a game's GPU row shows for the machine's devices (list_gpus, vk_api.inc): a driver's full name
// made short, cut to the row's width, two alike told apart. A header alone, with no Vulkan in it: the games' menus use it, and
// tests/gpu_name checks it on real drivers' strings. From rac1-native-game's src/platform/gpu_select.h (Options > Display > GPU).
#pragma once

#include <cctype>
#include <cstddef>
#include <string>
#include <vector>

namespace rac::vk {

// A device's name for the row, by general rules (no table of models): what is in parentheses or brackets dropped
// ("(RADV GFX1150)", "(R)", "(LLVM 19.1.7, 256 bits)") - unless the group starts with a vendor word, as a layer's
// "Microsoft Direct3D12 (NVIDIA GeForce RTX 3060)": then the group is the name; "Corporation" dropped; vendor words dropped from
// the front while more text follows; a trailing "Graphics" dropped when two words or more stay; a result under 3 characters: the
// full name. "AMD Radeon 890M Graphics (RADV GFX1150)" -> "Radeon 890M", "NVIDIA GeForce RTX 4070 Ti" -> "RTX 4070 Ti"
inline std::string gpu_short_name(const std::string& full) {
    auto lower = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    auto vendor = [&](const std::string& w) {
        const std::string l = lower(w);
        return l == "nvidia" || l == "geforce" || l == "amd" || l == "ati" || l == "intel" || l == "apple" || l == "qualcomm" || l == "microsoft";
    };
    auto words = [](const std::string& s) {
        std::vector<std::string> out;
        std::string cur;
        for (char c : s) {
            if (c == ' ' || c == '\t') {
                if (!cur.empty()) out.push_back(cur);
                cur.clear();
            } else {
                cur += c;
            }
        }
        if (!cur.empty()) out.push_back(cur);
        return out;
    };
    std::string outside, inside_vendor;
    for (size_t i = 0; i < full.size();) {
        const char c = full[i];
        if (c == '(' || c == '[') {
            const char close = c == '(' ? ')' : ']';
            size_t j = i + 1;
            int depth = 1;
            while (j < full.size() && depth > 0) {
                if (full[j] == c) ++depth;
                else if (full[j] == close) --depth;
                ++j;
            }
            const std::string group = full.substr(i + 1, (depth == 0 ? j - 1 : j) - (i + 1));
            const std::vector<std::string> gw = words(group);
            if (inside_vendor.empty() && !gw.empty() && vendor(gw[0])) inside_vendor = group;
            i = j;
            continue;
        }
        outside += c;
        ++i;
    }
    std::vector<std::string> w = words(inside_vendor.empty() ? outside : inside_vendor);
    for (size_t i = 0; i < w.size();) {
        if (lower(w[i]) == "corporation" && w.size() > 1) w.erase(w.begin() + static_cast<long>(i));
        else ++i;
    }
    while (w.size() > 1 && vendor(w[0])) w.erase(w.begin());
    if (w.size() > 2 && lower(w.back()) == "graphics") w.pop_back();
    std::string out;
    for (const std::string& x : w) out += (out.empty() ? "" : " ") + x;
    return out.size() < 3 ? full : out;
}

// `s` in at most `max` characters, "..." at its end when cut
inline std::string gpu_clip(const std::string& s, std::size_t max) {
    if (s.size() <= max || max < 4) return s;
    std::string out = s.substr(0, max - 3);
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out + "...";
}

// The row's texts for the devices `full`, in their order: the short names in at most `max` characters, the second of one short
// name " #2", the third " #3"
inline std::vector<std::string> gpu_labels(const std::vector<std::string>& full, std::size_t max) {
    std::vector<std::string> shorts, out;
    for (const std::string& name : full) {
        const std::string s = gpu_short_name(name);
        int same = 0;
        for (const std::string& o : shorts) same += o == s ? 1 : 0;
        shorts.push_back(s);
        const std::string suffix = same > 0 ? " #" + std::to_string(same + 1) : std::string();
        out.push_back(gpu_clip(s, max - suffix.size()) + suffix);
    }
    return out;
}

}  // namespace rac::vk
