// The content file system (see content_fs.h).
#include <rac/content/content_fs.h>

#include <rac/core/env.h>  // (rac_game_config.h: the game's environment prefix)

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <system_error>

namespace rac::content {

namespace fs = std::filesystem;

namespace {
// A folder's files, recursively, by their path relative to it ('/' separators), sorted (rac1's files_under)
std::vector<std::pair<std::string, fs::path>> files_under(const fs::path& dir) {
    std::vector<std::pair<std::string, fs::path>> out;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return out;
    for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        // (lexically, as cook.cpp's: fs::relative follows a link, and a linked file came out by its target's place, never found)
        out.emplace_back(it->path().lexically_relative(dir).generic_string(), it->path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

fs::path join(const fs::path& dir, const std::string& sub) { return sub.empty() ? dir : dir / sub; }
}  // namespace

void ContentFs::add_mount(Mount m) {
    std::scoped_lock lock(lock_);
    mounts_.erase(std::remove_if(mounts_.begin(), mounts_.end(), [&](const Mount& o) { return o.name == m.name; }),
                  mounts_.end());
    mounts_.push_back(std::move(m));
    std::stable_sort(mounts_.begin(), mounts_.end(), [](const Mount& a, const Mount& b) {
        return a.priority != b.priority ? a.priority > b.priority : a.name < b.name;
    });
    index_.clear();
}

std::vector<Mount> ContentFs::mounts() const {
    std::scoped_lock lock(lock_);
    return mounts_;
}

void ContentFs::clear_mounts() {
    std::scoped_lock lock(lock_);
    mounts_.clear();
    index_.clear();
}

void ContentFs::set_policy(std::string sub, Policy p, std::string use_label) {
    std::scoped_lock lock(lock_);
    for (PolicyEntry& e : policies_) {
        if (e.sub == sub) {
            e.policy = p;
            e.use_label = std::move(use_label);
            return;
        }
    }
    policies_.push_back({std::move(sub), p, std::move(use_label)});
}

const ContentFs::PolicyEntry* ContentFs::policy_entry(const std::string& sub, const std::string& rel) const {
    // the full path's longest matching subtree: "" matches all, "disc" matches "disc" and "disc/..."
    const std::string full = sub.empty() ? rel : rel.empty() ? sub : sub + "/" + rel;
    const PolicyEntry* best = nullptr;
    for (const PolicyEntry& e : policies_) {
        const bool match = e.sub.empty() || full == e.sub ||
                           (full.size() > e.sub.size() && full.compare(0, e.sub.size(), e.sub) == 0 && full[e.sub.size()] == '/');
        if (match && (best == nullptr || e.sub.size() >= best->sub.size())) best = &e;
    }
    return best;
}

Policy ContentFs::policy_of(const std::string& sub, const std::string& rel) const {
    std::scoped_lock lock(lock_);
    const PolicyEntry* e = policy_entry(sub, rel);
    return e != nullptr ? e->policy : Policy::kReplace;
}

void ContentFs::log(LogLevel lv, const std::string& line) const {
    if (log_) log_(lv, log_prefix_ + line);
}

bool ContentFs::safe(const std::string& rel) {
    if (rel.empty()) return false;
    const fs::path p(rel);
    if (p.is_absolute() || p.has_root_name() || p.has_root_directory()) return false;
    for (const auto& part : p) {
        if (part == "..") return false;
    }
    return true;
}

const ContentFs::Index& ContentFs::index_of(const std::string& sub) const {
    auto [it, fresh] = index_.try_emplace(sub);
    if (fresh) {
        Index& ix = it->second;
        ix.per_mount.resize(mounts_.size());
        for (size_t i = 0; i < mounts_.size(); ++i) {
            ix.per_mount[i] = files_under(join(mounts_[i].dir, sub));
            for (const auto& [rel, path] : ix.per_mount[i]) ix.files[rel].by_order.emplace_back(i, path);
        }
    }
    return it->second;
}

Resolved ContentFs::resolve(const std::string& sub, const std::string& rel, std::optional<std::uint64_t> expected_size) const {
    std::scoped_lock lock(lock_);
    Resolved base{join(base_, sub) / rel, nullptr};
    if (mounts_.empty() || !safe(rel) || (!sub.empty() && !safe(sub))) return base;
    const PolicyEntry* pe = policy_entry(sub, rel);
    const Policy pol = pe != nullptr ? pe->policy : Policy::kReplace;
    if (pol == Policy::kDeny || (pol == Policy::kSameSize && !expected_size)) return base;
    const Index& ix = index_of(sub);
    const auto it = ix.files.find(rel);
    if (it == ix.files.end()) return base;
    const Mount* winner = nullptr;
    fs::path chosen;
    for (const auto& [mi, path] : it->second.by_order) {
        const Mount& m = mounts_[mi];
        if (pol == Policy::kSameSize) {
            std::error_code ec;
            const std::uint64_t have = fs::file_size(path, ec);
            if (ec || have != *expected_size) {
                log(LogLevel::kWarn, rel + ": " + m.name + "'s file is " + std::to_string(ec ? 0 : have) + " bytes, the disc's " +
                                         std::to_string(*expected_size) + ": not used (a mod's disc file keeps the original's size)");
                continue;
            }
        }
        if (winner == nullptr) {
            winner = &m;
            chosen = path;
        } else {
            log(LogLevel::kWarn, "conflict: " + rel + " from " + winner->name + " (priority " + std::to_string(winner->priority) +
                                     ") over " + m.name + " (priority " + std::to_string(m.priority) + ")");
        }
    }
    if (winner == nullptr) return base;
    if (pe != nullptr && !pe->use_label.empty()) log(LogLevel::kInfo, pe->use_label + " " + rel + " from " + winner->name);
    return Resolved{std::move(chosen), winner};
}

std::vector<std::pair<std::string, Resolved>> ContentFs::list(const std::string& sub) const {
    std::scoped_lock lock(lock_);
    std::vector<std::pair<std::string, Resolved>> out;
    if (mounts_.empty() || (!sub.empty() && !safe(sub))) return out;
    const Index& ix = index_of(sub);
    std::map<std::string, size_t> winner;  // rel -> the mount that gave it
    for (size_t i = 0; i < mounts_.size(); ++i) {
        for (const auto& [rel, path] : ix.per_mount[i]) {
            const PolicyEntry* pe = policy_entry(sub, rel);
            if (pe != nullptr && pe->policy == Policy::kDeny) continue;
            const auto [it, fresh] = winner.emplace(rel, i);
            if (!fresh) {
                const Mount& w = mounts_[it->second];
                log(LogLevel::kWarn, "conflict: " + sub + "/" + rel + " from " + w.name + " (priority " + std::to_string(w.priority) +
                                         ") over " + mounts_[i].name + " (priority " + std::to_string(mounts_[i].priority) + ")");
                continue;
            }
            out.emplace_back(rel, Resolved{path, &mounts_[i]});
        }
    }
    return out;
}

bool mods_wanted(bool headless) {
    const char* e = std::getenv(RAC_ENV("MODS"));
    if (e != nullptr && std::strcmp(e, "0") == 0) return false;
    if (e != nullptr && std::strcmp(e, "1") == 0) return true;
    return !headless;
}

}  // namespace rac::content
