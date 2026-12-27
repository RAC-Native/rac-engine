# Branches and releases

| Branch | What it is |
| --- | --- |
| `main` | the engine of the released games; merged from `dev` at a release of every game, never pushed to directly |
| `dev` | the one development branch: every change lands here first (pull requests and merges) |
| `feat/<name>`, `fix/<name>`, `port/<name>`, `<game>/<name>` | short-lived work, merged into `dev` and deleted, or deleted unmerged |

No other long-lived branch: `design/native`, `engine-1.0`, `integ/*`, `dl/native` and the like are retired (their content is on
`dev`, or kept on a short-lived branch until it is merged or dropped).

A change to what a game includes or calls (a public header, a CMake file, a module's sources) is compiled against every game before
it lands: `python3 tools/checks/games_compile.py`, from the branch, with the games' clones beside this one. No disc is needed. It
says which game breaks and where, and whether that game also breaks with the engine it pins. A name added to a header counts: a game may
have the same one (RAC2 had its own `cast_view`, #145). Prefer to keep an old name beside the new one until the games have moved.

## Releases

A release is an annotated tag `vX.Y.Z` on `dev`, with `project(rac-engine VERSION X.Y.Z)` in CMakeLists.txt and its entry in
CHANGELOG.md. Until 1.0: the minor number rises when a game must change to follow (a public header, a knob, a module's
contract), the patch number for fixes alone.

The games pin `engine/` to a release only, and say it in `RAC_GAME_ENGINE_VERSION` (the configure stops when they differ).
A game never pins a commit between two releases, nor a branch other than `dev`: when a game needs an engine change, the change
lands on `dev` and a release (often a patch, 0.1.1) is tagged for it. Each game's `tools/check_engine_pin.py` and its
pre-push hook refuse any other pin (docs/branches.md in each game).
