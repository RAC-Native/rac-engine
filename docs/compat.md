# Compatibility matrix

For each game, the engine commit its gate last passed on (docs/DESIGN.md section 5, rule 6). A game's engine bump is its own
commit in the game's repository, merged only after that game's gate passes against its unchanged goldens; each bump adds a
row here.

| game | engine commit | game commit (merge) | date | gate | notes |
|---|---|---|---|---|---|
| rac3-native-game | `a4e3c94` (a0-pad) | `wip/a0` `03c07ca` (status line `d2d8551`), merged into main | 2026-12-05 | `gate.sh` PASS, 1363 s: engine, codegen `38603b01f036`, build, oracle 15 checks, 14 tours, guard | the first attachment: `rac::core`, `rac::pad`; also the vibe run byte-identical and objdump of the moved objects the same (DESIGN.md section 8) |

Pending removals (an old path kept until every attached game has switched): none.
