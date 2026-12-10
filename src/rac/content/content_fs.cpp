// The content file system (see content_fs.h).
#include <rac/content/content_fs.h>

#include <rac/core/env.h>  // (rac_game_config.h: the game's environment prefix)

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>
#include <system_error>

namespace rac::content {

namespace fs = std::filesystem;

void ContentFs::add_mount(Mount m) {
    mounts_.erase(std::remove_if(mounts_.begin(), mounts_.end(), [&](const Mount& o) { return o.name == m.name; }),
                  mounts_.end());
    mounts_.push_back(std::move(m));
    std::stable_sort(mounts_.begin(), mounts_.end(), [](const Mount& a, const Mount& b) {
        return a.priority != b.priority ? a.priority > b.priority : a.name < b.name;
    });
}

void ContentFs::clear_mounts() {
    mounts_.clear();
    logged_.clear();
}

void ContentFs::set_policy(std::string prefix, Policy p) {
    for (auto& [k, v] : policies_) {
        if (k == prefix) {
            v = p;
            return;
        }
    }
    policies_.emplace_back(std::move(prefix), p);
}

Policy ContentFs::policy_of(const std::string& rel) const {
    size_t best = 0;
    bool found = false;
    Policy p = Policy::kReplace;
    for (const auto& [k, v] : policies_) {
        if (rel.compare(0, k.size(), k) == 0 && (!found || k.size() >= best)) {
            best = k.size();
            found = true;
            p = v;
        }
    }
    return p;
}

void ContentFs::log(const std::string& line) const {
    if (log_ && logged_.insert(line).second) log_(log_prefix_ + line);
}

bool ContentFs::safe(const std::string& rel) const {
    if (rel.empty()) return false;
    const fs::path p(rel);
    if (p.is_absolute() || p.has_root_name() || p.has_root_directory()) return false;
    for (const auto& part : p) {
        if (part == "..") return false;
    }
    return true;
}

Resolved ContentFs::resolve(const std::string& rel, std::optional<std::uint64_t> expected_size) const {
    Resolved base{base_ / rel, nullptr};
    if (mounts_.empty() || !safe(rel)) return base;
    const Policy pol = policy_of(rel);
    if (pol == Policy::kDeny) return base;
    if (pol == Policy::kSameSize && !expected_size) return base;
    const Mount* winner = nullptr;
    fs::path winner_path;
    for (const Mount& m : mounts_) {
        fs::path p = m.dir / rel;
        std::error_code ec;
        if (!fs::is_regular_file(p, ec)) continue;
        if (pol == Policy::kSameSize) {
            const auto size = fs::file_size(p, ec);
            if (ec || size != *expected_size) {
                log(m.name + ": " + rel + " is " + (ec ? std::string("unreadable") : std::to_string(size) + " bytes") +
                    ", not the " + std::to_string(*expected_size) + " it must be: not used");
                continue;
            }
        }
        if (winner == nullptr) {
            winner = &m;
            winner_path = std::move(p);
        } else {
            log("conflict: " + rel + ": " + winner->name + " over " + m.name);
        }
    }
    if (winner == nullptr) return base;
    return Resolved{std::move(winner_path), winner};
}

std::vector<std::pair<std::string, Resolved>> ContentFs::list(const std::string& sub) const {
    std::map<std::string, Resolved> found;  // (sorted by path: a stable order whatever the file system gives)
    if (!sub.empty() && !safe(sub)) return {};
    for (const Mount& m : mounts_) {
        const fs::path root = sub.empty() ? m.dir : m.dir / sub;
        std::error_code ec;
        if (!fs::is_directory(root, ec)) continue;
        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            const std::string rel = it->path().lexically_relative(root).generic_string();
            const std::string full = sub.empty() ? rel : fs::path(sub).generic_string() + "/" + rel;
            if (policy_of(full) == Policy::kDeny) continue;
            auto [at, fresh] = found.try_emplace(rel, Resolved{it->path(), &m});
            if (!fresh) log("conflict: " + full + ": " + at->second.from->name + " over " + m.name);
        }
    }
    return {found.begin(), found.end()};
}

bool mods_wanted(bool headless) {
    const char* e = std::getenv(RAC_ENV("MODS"));
    if (e != nullptr && std::strcmp(e, "0") == 0) return false;
    if (e != nullptr && std::strcmp(e, "1") == 0) return true;
    return !headless;
}

}  // namespace rac::content
