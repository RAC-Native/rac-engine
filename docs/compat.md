# Compatibility matrix

For each game, the engine commit its gate last passed on (docs/DESIGN.md section 5, rule 6). A game's engine bump is its own
commit in the game's repository, merged only after that game's gate passes against its unchanged goldens; each bump adds a
row here.

| game | engine commit | game commit (merge) | date | gate | notes |
|---|---|---|---|---|---|
| rac3-native-game | (A0, recorded after the gate) | | 2026-12-05 | | the first attachment: `rac::core`, `rac::pad` |

Pending removals (an old path kept until every attached game has switched): none.
