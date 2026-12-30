#pragma once
#include <rac/mods/choices.h>
#include <rac/texture_packs/packs.h>
#include <algorithm>

namespace rac::mods {
// A single absolute UTF-8 path in the existing choices file. Neither a mod root
// nor a mount point: only the texture reader may open files below this path.
template<class Row>
void add_pack_choice(std::vector<Row>& rows, const Choices& choices, std::string_view game) {
    if (game.empty()) return;
    for (const auto& [key, choice] : choices) {
        if (!key.starts_with(packs::external_prefix)) continue;
        auto p = packs::external(key, game);
        if (p.source.empty()) continue;
        std::erase_if(rows, [&](const Row& row) {
            std::error_code ec;
            return !row.texture_pack.empty() && std::filesystem::equivalent(row.texture_pack, p.source, ec);
        });
        auto& row = rows.emplace_back();
        row.folder = key;
        row.name = std::move(p.name);
        row.texture_pack = std::move(p.source);
        row.enabled = row.active = choice == Choice::kOn;
        break;
    }
}
} // namespace rac::mods
