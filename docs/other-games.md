# One game's content in another

A player who has set up two of the four games has both discs' contents on the computer. This page is how one game reads another's: an
object left out of the first game that survives in the museum of the second, a mod's level with a third game's textures. Nothing of a
disc is ever in our repositories or releases: what crosses is read from the player's own image, on the player's computer, and kept there.

It is [modding.md](modding.md) section 8's first level (assets, no code). Weapons and enemies of another game are not in it, and
[what they would need](#what-this-leaves-open) is at the end.

| piece | where | state |
|---|---|---|
| where the other games are | `rac/games/installed.h` (module `games`) | built, `tests/games` |
| the levels of any of the four games' discs | `rac/borrow/level_disc.h` (module `borrow`) | built, `tests/borrow` on discs made there; every texture of the four real discs read (`rac-borrow check`), RAC1's moby textures equal to its setup's |
| a mod's wants, the cache, reading a texture | `rac/borrow/borrow.h` | the same |
| a sample of a level's sounds | `rac/formats/sound_bank.h`, the same two files of `borrow` | built, `tests/borrow`; every sound of the four real discs read, a few written out and measured, none listened to |
| finding what to borrow | `rac-borrow` (target `rac_borrow_tool`): lists a level's textures and sounds with their fingerprints, writes one to look at or listen to | as those |
| a game or its mods asking for it | each game | [section 6](#6-how-a-game-asks-rac1-first); RAC1's textures written (its PR 282), not run in the game yet |
| models, animations | the same way, one kind at a time | not started |

**Without the other games nothing changes.** Both modules are opt-in, a game asks for something only when an option or a mod wants it, and
"not there" is an ordinary answer: what wanted it stays as the original has it.

## 1. Finding a game

`rac::games` answers three questions, and only reads:

- `installed(game)`: its folder. The first of these whose `assets` folder is there (what the setup makes; a bare clone has nothing to give):
  1. the launcher's list, `games.<id>.dir` in its `launcher.json` (`%APPDATA%\RAC Native Launcher`, `~/.config/RAC Native Launcher`,
     `~/Library/Application Support/RAC Native Launcher`);
  2. a folder named after the game (`rac2-native`, `rac2-native-game`) beside this game's: installed by hand, or both moved together;
  3. `~/RAC-Native/<project>`, where the launcher installs.
- `discs(game)`: the images its setup was given and that are still there, with each one's boot file, version and region. An image is known by
  what it boots (`SCUS_972.68` is Going Commando, NTSC-U), never by its name, so a wrong path cannot pass one game's disc for another's.
  A game may have several (RAC1's and RAC2's data discs); the one it plays from is the first.
- `card_places(game)`: where its memory card may be, for the bonuses the games give for each other's saves. A card outlives its game, so
  this answers for a game that is no longer installed.

Each has a variable that is used alone when it is set (`RAC2_GAME_DIR`, `RAC2_ISO`, `RAC2_MEMCARD_DIR`; `none` for "not there"): a test or a
development build never reaches the player's own files.

| what happens | what is answered |
|---|---|
| the game was never installed, or removed | nothing: no content, and the card if there is one |
| its folder was moved | the launcher's list has the new one once the player locates it there; until then the other places are tried |
| the disc image was moved or deleted | the game is installed, with no disc: no content until its setup is given the image again |
| the game was updated | nothing changes: content comes from the disc, not from what that version's setup made of it |
| the disc is another region's | another boot file: see the wants below |

Content comes from the **disc**, not from `assets/generated`: a setup's files change with each version and each game writes its own.

## 2. What differs between the four games

Read from the engine's readers and the games' format pages.

| | RAC1 | RAC2 | RAC3 | Deadlocked | to cross |
|---|---|---|---|---|---|
| finding a level | table at sector 1500 | `G/LEVEL<n>.WAD` | table at sector 1001 | table at 1001, other offsets | `rac/borrow/level_disc.h`, one entry a game |
| packing | WAD LZ | the same | the same | the same | nothing |
| level index, class and texture tables | one layout | the same | the same | the same | `rac/formats/level_core.h` |
| textures | 8-bit, palette, up to 4 mips | up to 3 | the same | the same, the texels in the GS's block order | nothing: `decode_texture` puts them in rows |
| sounds | 989snd bank, ADPCM | the same format | newer rules (group curves, duckers) | RAC3's | the samples cross; a cue's program goes by its own game's rules (`rac/sound`) |
| ground | one layout | the same | the same | `rac/formats/terrain.h` | little |
| ties | RAC1's own vertices and colours | RAC2's | RAC2's, another head | RAC2's | RAC1's reader into the engine's mesh |
| moby models | RAC1's own packets | `rac/formats/moby_class.h` | the same | the same | the same: RAC1's reader into `MobyClass` |
| animations | keyframes, one pose routine | the same | the same | poses made elsewhere | the skeleton comes with its model; Deadlocked's need work |
| behaviour | code | code | code | code | does not cross |

So textures first (nothing to convert), then sounds' samples, then still models, then animated ones.

Where a level's bank of sounds is: RAC1, the data file's second pair; RAC2 and RAC3, the header's `+0x18`, and `+0x48`, `+0x50`, `+0x58`
for its three chunks'; Deadlocked, the header's `+0x20`, and 128 pairs from `+0x860` for its missions' (found by looking for every bank of
the disc: all 47 levels have the first).

## 3. Asking for something

A content's id is modding.md's (L3): `<game>:<level>:<kind>:<name>`. For a texture: `rac2:5:texture:moby.12`, number 12 of level 5's
moby textures. For a sound: `rac2:5:sound:bank.12`, a **sample** of the level's bank (`chunk0` to `chunk2`: its chunks'; `mission0` and on: Deadlocked's missions'), numbered by its
place in it: a sample played at another note or with another envelope is another number. What crosses is the recording, its rate and its
envelope; when it plays, how loud and with what else is the borrower's to say.

A mod names what it borrows in its `mod.json`, an item of ours in the same form in its own table:

```json
"borrows": {
  "museum-sign": { "from": ["rac2:5:texture:moby.12", "rac3:3:texture:moby.40"], "is": "6f1d…32 hexadecimal digits" }
}
```

- The **name** is what the mod's files and code call it. They never name a disc.
- **`from`** is one id or several, tried in order: the first that is there is used. This is how an item covers two regions whose numbers
  differ, or two games that both have the object.
- **`is`** is the content's own fingerprint, written by the tool that finds it (`rac-borrow list rac2 5 moby`, or `sound`). With it, a number that means something else on the player's
  disc (another region, a prototype, a changed image) is refused instead of shown. An item of ours always has it.

What is not there is said in words a menu can show: "Needs Going Commando", "Going Commando's disc image is not where it was", "Not on this disc of Going Commando".
The mod still loads. Whether it can do without is the mod's to say (an optional sign) or not (`"required": true` in the entry: the mod is
off, with that reason).

## 4. The cache

The first use reads the level from the image (tens of milliseconds, on a thread of its own or while a level loads) and writes the
converted item under the game's data folder:

```
borrowed/v1/rac2-SCUS_972.68-<disc>/5/texture-moby.12.mrpt
borrowed/v1/rac2-SCUS_972.68-<disc>/5/sound-bank.12.vag
```

- `<disc>` is a fingerprint of the image: its size, its SYSTEM.CNF and its table of levels. Moving the image keeps the cache, another image
  has its own. (An image edited in place without touching its tables is not noticed; `is` notices.)
- `v1` is the converter's version: a new one reads the discs again.
- A sound is kept as a VAG file, the console's own format: `rac/sound/streams.h` plays it as it is.
- Files are written whole or not at all, and one that does not read back is made again.
- The cache is used only while the disc it came from is found. Without the disc the item is not there, and the files wait for its return.
- It may be deleted at any time. It is the disc's content: never put it in a mod, a bug report or a release.

## 5. The earlier games' saves

The later games look on the memory card for the earlier ones' saves and reward them. On a PS2 all share a card; here each game keeps its
own, so `rac/games/earlier_saves.h` finds the other games' save folders and the game shows them on its card, in memory
(`mc_card_show_files`): the other game's files are only ever read. The rules are the games' own code's (read in the North American discs):

| game | looks for | when | gives |
|---|---|---|---|
| Going Commando | RAC1's folders, all three regions | the special vendor's window opens (level 4) | the Bomb Glove, Walloper, Decoy Glove, Visibomb Gun and Tesla Claw at no cost, each one owned in a RAC1 save |
| Up Your Arsenal | RAC1's (three) and RAC2's (four) | at the start, before a game is loaded; the vendor's "Employee Special Discount"; the special vendor on Aquatos | 10 % off weapons and mods (not ammo) with the Hologuise owned in RAC1; the Miniturret Glove, Lava Gun, Bouncer, Shield Charger and Plasma Coil free, each one owned in RAC2 |
| Deadlocked | the same as Up Your Arsenal | at the start | nothing that we could find: it keeps the answer in its save, and no code found reads it. So its port shows it no earlier saves |

- **What counts is what the save owns**, not that it exists: a new game's save is found and gives nothing. Every slot and region counts.
- **Regions**: each game tries every region's folder whatever its own disc is, so a European RAC1 and an American RAC2 work together.
- Going Commando does not keep the answer in its save (the RAC1 save must still be there next time); Up Your Arsenal does.
- **A damaged, cut short, missing or unreadable save** is shown as zeros, which the games pass over. As it is, the original leaves the rest of
  the folder unread, and in one case leaves the file open. A folder without one whole save is not shown.
- An oddity left as it is: of RAC2's folders, Up Your Arsenal starts from save 0 for the American disc's, 1 for the European, 2 for the
  Japanese, 3 for the Korean. Our RAC2 plays the American disc.
- Each game has a setting that turns the search off, and a variable that names a folder for a test. `tests/games/made_saves.py` makes
  saves with chosen items for one.

## 6. Online

Borrowed content is looks and sounds: it never decides anything in the game, so players with and without the other game can play
together, as with texture packs. Something that would change the simulation (a model's collision, a placed object) must follow the rule for added
content: everybody has it, or it is closed.

## 6. How a game asks: RAC1 first

The engine's side is done: `read_wants` and `Store`. This is what a game adds, the same in each, and the smallest use of it in RAC1.
RAC1's part is `runtime/kernel/mods_borrow.cpp` (its PR 282).

**At the start**, once the mods folder is read and before anything is drawn, for each mod the player has on:

1. `read_wants` on its `mod.json`. No `"borrows"`: nothing more happens, and with no such mod no other game is even looked for.
2. One `Store::get` with the wants of all of them, so a disc's level is read once. The first start after a mod is turned on reads the
   discs, the next ones the cache. It is done before the mods are declared on, because a mod may be off for lack of something.
3. What came is kept by mod and name; the code that needs it asks for the name.

| what came | what the player sees |
|---|---|
| everything | nothing: the mod is on |
| something missing, not `required` | the mod is on, without that; the original's texture or sound stays. One line in the log says what and why |
| something `required` missing | the mod is off for this run, and its row on the Mods page says "Needs a game", the help which ("Needs Going Commando") |
| the other game installed later | found at the next start: nothing to turn on again |

RAC3 and the games on `rac::mods` give the reason from `Config::check`, which sets `Mod::needs_game` too ([mods-menu.md](mods-menu.md)); RAC1, which reads its own
manifests, needs one more reason beside `level_wait` and `code_wait`.

**The first example: a texture pack with no pictures in it.** RAC1's mods already replace a texture by the hash of its content
(`textures/<hash>.png`). The same table may name something borrowed:

```json
{
  "name": "Megacorp vendor",
  "borrows": { "megacorp": { "from": ["rac2:1:texture:moby.58"], "is": "a3c42244df3728be2703aaf57410ce8d", "required": true } },
  "textures": { "84c99a73cf99b380": "megacorp" }
}
```

The mod is one text file: numbers and names, nothing of either disc, so it can be shared and may be in our repository. In RAC1's code:

- `runtime/kernel/mods_borrow.cpp`, called by `mods.cpp`: the step above, and the reason on the Mods page;
- `src/game/render/texture_mods.cpp`: an index entry is a PNG or a borrowed texture. The latter's first mip through its palette gives the
  pixels a decoded PNG would (both have the GS's alpha); the smaller mips, the memory limit and the drawing stay as they are;
- `borrow` and what it needs in the game's list of engine modules.

Two mods for the same hash follow the load order, as two PNGs do.

It is done when: with the mod, the vendor's Gadgetron sign reads Megacorp; with `RAC2_ISO=none` and `RAC2_GAME_DIR=none` the row says "Needs Going
Commando" and the picture is the original's, pixel for pixel; with no mod on, no file outside the game's own is opened. A sign and not a
crate: a texture is laid out for its model, and the two games' signs share one layout, while Going Commando's crates that look different are laid out
differently (the one laid out as RAC1's looks the same).

**Then**, each on its own: a level mod's `sound` line taking a borrowed name where it takes a file (the setup puts it in the mod's build, on
the player's computer); RAC3 through `rac::mods`; an option of the game itself, for content the first game lost and a later one kept.

## What this leaves open

- **Weapons and enemies of another game.** Their models, animations and sounds are assets and will cross as above. Their behaviour is code
  written against one game's memory; it needs the shared moby system (DESIGN.md section 7) and is a rewrite per weapon. The ids and
  the wants need no change for it: a weapon would be a mod with code that borrows its parts.
- **Discs without an installed game.** Only what a setup was given is used, so nobody's folders are searched for images.
