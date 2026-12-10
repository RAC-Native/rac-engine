#pragma once
// rac/content/cook_tools.h — the engine's asset converters (tools/cook: textures.py, models.py, through rac_cook.py) as
// Cookers (cook.h), so a game's setup and the editor cook a mod's textures and models as they cook its level (docs/modding.md,
// section 4 "L2"). A step's inputs are its subtree of the mod (textures/, models/); its build goes under the build's folder
// with a record of its own, <build>/<step>.json: {"cooker": <step>, "version": <n>, "inputs": "<stamp>"}, written here and
// read here (the engine's record, not a game's). build_check() then says whether the build can be used, in the words of
// cook.h. The converters are Python (they run where the setup runs); `tools_dir` is the engine's tools/ folder as the game
// installs it, `python` the interpreter (rac::platform::python_program() by default).

#include <rac/content/cook.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace rac::content {

class ToolCooker : public Cooker {
public:
    // step: one of rac_cook.py's steps ("textures", "models"; a game's own, as "rac3-gameplay", by its name); its third
    // argument the request's data_root
    ToolCooker(std::string step, std::filesystem::path tools_dir, std::string python = {});
    const char* name() const override { return step_.c_str(); }
    std::int64_t version() const override;
    std::uint64_t inputs(const std::filesystem::path& mod_dir) const override;
    std::vector<std::string> outputs() const override;  // the record and the log (the converted files depend on the mod)
    CookResult cook(const CookRequest& r) override;     // runs the step, then writes the record (only when it succeeded)

    // Why the build in `build_dir` cannot be used for the mod ("" when it can): build_check with this step's record
    std::string check(const std::filesystem::path& mod_dir, const std::filesystem::path& build_dir) const;
    // The step's record in `build_dir` (std::nullopt: none)
    std::optional<BuildRecord> read_record(const std::filesystem::path& build_dir) const;

private:
    std::string step_;
    std::filesystem::path tools_dir_;
    std::string python_;
};

// The steps there are, in the order a setup runs them
std::vector<std::string> tool_steps();

}  // namespace rac::content
