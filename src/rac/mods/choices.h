#pragma once
// rac/mods/choices.h — the player's choices of mods, mods.txt's text (library.h). Alone, so a game that finds its mods with code of
// its own (rac1) keeps the same file.

#include <map>
#include <string>
#include <string_view>

namespace rac::mods {

enum class Choice { kOff, kOn, kOnCode };  // kOnCode: on, its code confirmed
using Choices = std::map<std::string, Choice>;  // by the mod's folder

// mods.txt's text read and written (a line that is not a choice is skipped)
Choices parse_choices(std::string_view text);
// `about`: the comment's first line, after "# "
std::string choices_text(const Choices& choices, std::string_view about);
// Whether a mod is on: `wanted` its choice (null: never chosen), `code` it contains code, `asked` the choices are the player's (a test
// run without them has every mod on, one with code only when confirmed)
bool choice_on(const Choice* wanted, bool code, bool asked);

}  // namespace rac::mods
