# Changelog

rac-engine's releases. Each is an annotated tag `v<version>` on `dev`; the games pin their `engine/` submodule to a tag,
never to a commit between two of them, and move to a newer one on purpose (a game's own commit "engine: v<version>").
The version is in CMakeLists.txt (`project(rac-engine VERSION ...)`, `RAC_ENGINE_VERSION`). Until 1.0 the minor number
rises when a game has to change to follow (a header, a knob, a module's contract), the patch number for fixes alone.

## Not released

- **Direct3D 12**: indexed indirect draws whose commands go past the end of their buffer are skipped and said once, as the plain ones
  already were; the swapchain's wait handle is closed with the renderer. No header to change.
- **level** can draw the far shrubs whose placement has a size of zero with the four fixed corners of their class, where nothing was seen before
  (RAC3's lanterns in Florana). A game has to ask for it with `GcTables::local_shrub_quads`; without it nothing changes. Not on the Wii U yet.
- **moby** has more of the object services that RAC1, RAC2 and RAC3 share (docs/shared-moby.md): the private words, group operations,
  directed hits on a list and queries (`private_words.h`, `group_ops.h`, `hit_list.h`, `queries.h`, new); the visible queue, the load and
  frame update passes, the animation layers, the joint overrides and the animation's advance (`update.h`, `layers.h`, `advance.h`, new).
  Nothing calls them until a game does. `retire_children` can hand its callback the child's slot too; callers need no change.
- **motion** (new, opt-in, docs/motion.md): pictures between two steps of a game, taken from RAC1. An even grid of pictures at any refresh
  rate and the choice of how many a step gets, the camera and the objects carried forward, the joints posed again from a private copy of
  their animation, what is held follows who holds it, and a check of each guess against the step that came. It needs the game's
  `glm_headers`. **anim** has `pose_snapshot` for it, the same solver over that copy; `pose_joints` gives what it gave.
- **tools/editor** opens the player's own copy of the Night Arena, has undo and redo, and cooks and plays the edited project with settings and
  saves of its own (docs/editor.md). Play needs a RAC1 build with `--play-edit`. `examples/five-taps` is a small plugin to start from.
- **sdk**: the RAC1 profile mirrors ABI 21; ABI 20 is kept in `sdk/profiles/abi20`.
- **gx2**: at the lower levels of detail the ground came apart near the camera on a Wii U. The terrain's vertices that pass to the next
  detail read their parents from a copy of the vertices now: read from the memory their own attributes come from, some were wrong. No
  header to change; a level's terrain takes its vertices' room twice (2.3 MB on RAC1's Veldin).

## 0.1.39 (2027-01-02)

A save file cut short is put right when the save data is made again, for RAC2 0.3.0 and Deadlocked. Nothing in the headers changes: the
games need only the new pin.

- **ps2**: with `mc_card_keep_saves`, a save file cut short (longer than 8 bytes, shorter than the game makes it) is made again when the
  player says yes to making the save data, once a copy of it is in `<card>-backup/<folder>-cut`. It counted as a save before: it was
  never put right, RAC2 then showed every slot as empty, and the slot picked was written over. A file of whole length stays as it is. No
  header to change; RAC2 and Deadlocked have it on today.
- **tools/skin**: a program that helps make a skin for Ratchet from the textures of the player's own disc, American or European 2.00. It is
  no part of the games (docs/make-a-skin.md).

## 0.1.38 (2027-01-01)

Debug tabs for a level's lights and materials, three more object services shared by RAC1, RAC2 and RAC3, and fixes for Deadlocked's
co-op, macOS and texture packs on shared graphics memory.

**Moving a game from 0.1.37** means setting `RAC_GAME_ENGINE_VERSION` and the `engine/` submodule to the new tag together. No header
to rename or new knob to set.

- **look** has Lights and Textures tabs (`look/tabs.h`, `look/edit.h`, new, opt-in). A game links `edit.cpp`, `tabs.cpp` and `pick.cpp`
  in its debug tools only, and turns on `RAC_LOOK_PREVIEW` for the picked surface's highlight. A surface or object is picked in the
  picture, lamps and materials are changed live, with undo, reload and save. Saving keeps the lines and comments the editor does not
  know and the previous file as `.bak`, and stops if the file changed on disk meanwhile. Mod files are read only. RAC2 is the first
  game to link them.
- **scene** fades the slope of the long waves with distance on water that reflects only the sky, where regular bands stayed before.
  Only the lit shaders of the engine's own world (`RAC_LOOK_SCENE`) change, so RAC1's water does not.
- **moby** has `moby_is_class_0x47` and `moby_copy_hero_color` (`properties.h`, new) and `moby_seq_relocate` (`relocate.h`, new), for
  RAC1, RAC2 and RAC3 (docs/shared-moby.md). Nothing calls them until a game does.
- **ps2** carries out PMSUBH, PREVH and PSLLH in the EE interpreter with `RAC_KNOB_EE_MMI_HALF`. Deadlocked's co-op met PMSUBH in an
  object's colours; it was skipped with a warning before.
- **net** reads the numbers of its JSON on macOS with Xcode 16, whose library has no `from_chars` for floating point.
- **texture_packs** counts the system memory an integrated GPU can use with OpenGL (`gl_memory.h`), so a pack is not made smaller than
  needed. A GPU it cannot tell to be a shared one keeps the smaller budget.

**Known, not settled in this release**:
- the tabs need Vulkan on Windows; with DirectX 12 they say so. Edits not saved are lost when the level changes.
- changing tab with a real click has been tried on Linux only.

## 0.1.37 (2026-12-30)

A host can go on when a guest is late. A game can take PCSX2 texture packs through Mods, the shared materials for its native world
and Clank's eye colour from a skin.

**Moving a game from 0.1.36** means setting `RAC_GAME_ENGINE_VERSION` and the `engine/` submodule to the new tag together. No header
to rename or new knob to set. The new last arguments of `WorldRenderer::set_light` and `Session::kick` have defaults, so calls stay
as they are. A game's own layout for `moby_take_hit` must give or inherit `kHitSlot` and `kHitTarget`. A game that compiles the lit
`world.frag` itself needs the include directory `rac_engine_look_glsl` gives it. The engine's four layouts and
`rac_engine_scene_shaders` need nothing from the game.

- **moby** takes the slot of a hit in the moby and the target in the hit from each game's layout, at the same offsets as before.
  `hit_record.h` (new) fills the record a hit leaves for an object, with a direction or without, for RAC1, RAC2 and RAC3. Without a game
  image 15 programs in `tests/moby` now check fingerprints on the same cases they compare with the game's own code. Among them are
  an animation of one frame and joints not assigned yet.
- **texture_packs** (new, opt-in) and **mods** read PCSX2 packs (docs/pcsx2-packs.md). A game names `texture_packs` in
  `RAC_GAME_MODULES`. Mods finds `<serial>/replacements` and `<serial>.zip` for that game in `mods/`, without a build or a manifest.
  Each pack is off until the player turns it on and starts the game again. A DDS or PNG is found by the original indices and
  palette, first with the mip levels given, then by the first level alone. A miss leaves the original. A line `pcsx2@<path> on` in
  `mods.txt` (the launcher writes it) names a pack kept anywhere else. A level's textures are matched before any is decoded, and how
  large each becomes follows the free video memory the driver reports (Vulkan, DirectX 12, OpenGL where it can tell) and the free RAM.
  Without a report the limits are fixed ones. `RAC_PACK_AUDIT=1` logs the choices.
- **gs** and **ps2** (group `gs_emu`, both forms) keep the original pixels in `TexImage::px`. To draw the replacement a game's own
  renderer reads `display()`, as **gs_gpu** does. Even a rectangle clamped on both axes can have its own picture. The GS, the MRP's
  full textures and **level**'s sky and particles keep their sizes. The level's mesh builder can use larger pictures as memory allows.
- **tools/pcsx2** has `census.py` to check a pack's names against the original tables or a GS trace.
- **scene** draws the lit world and objects with **look**'s material shaders. `Material` (**facade**, `scene.h`) adds puddles, water,
  quicksand, grass and glass to metal, wet, lava and mud. In `rac/look/scene.h`, `scene_glow` takes the material and the glow
  separately and `emitter_light` turns a light's offset and aim with the object, without scaling the offset. Classes sharing a
  texture array can each have their own materials (`WorldRenderer::set_light`, first glow by range, by texture as before if omitted).
- **gs_gpu** gives the game's shader a slot for a moby on the MRP's simple path (`Hooks::moby_material`, high half of the mip word).
  1 to 255 name a surface, 256 gives point lights alone, 0 (the default) draws as before.
- **skin** reads the colour of the eyes at the height of the pulse (`Skin::eyes`, docs/skins.md). With `"eyes": "#rrggbb"` in
  `skin.json` a skin can leave out `textures` altogether. A bad colour is reported and leaves good textures usable.
- **net** lets the host go on without a guest's records (docs/online.md, 9.35). The game sets `LockstepConfig::wait_us` (0, off by
  default) and sets `late` to its `LateRecords` to fill in the missing records. With `may_go_on_without()` it names the guests that offer
  `engine.catch_up`. The host waits for the others as before and for all through loads marked with `wait_for_all()`. A guest plays
  the ticks it missed (`behind()`) faster than they pass. One too far behind (`most_behind`, 600 ticks by default) leaves the session
  (`Reason::kLeftBehind`) or just its room (`poll_left_behind()`).
- **net** has `PadLateRecords` (`rac/net/pad_late.h`) for the pad. The sticks stay where they were for 15 ticks, and so do buttons
  held for long. A recent tap that came too late can still count once. The next and previous item, the mouse's movement and the game's own
  flags (bits 2 to 6) are carried over too.

**Known, not settled in this release**:
- `wait_us` has run in this form on a simulated network only, in no game yet. A game that sets it has to play the missed ticks without
  drawing them and to handle `Reason::kLeftBehind`.
- a texture pack is read while the level loads: a large one is a pause the player can see.

## 0.1.36 (2026-12-29)

The object services RAC1, RAC2 and RAC3 each had a copy of (or ran translated) are one copy here, on a description of each game. Nothing
changes for a game that does not include them.

**Moving a game from 0.1.34**: set `RAC_GAME_ENGINE_VERSION` and the `engine/` submodule to the new tag together; nothing a game calls
is renamed or removed.

- **moby** (docs/shared-moby.md), headers only: animation records, clock and key selection (`anim_record.h`, `anim_time.h`, `animation.h`,
  `set_anim.h`); the pose of the joints, whole, by chains or by layers (`local_pose.h`, `masked.h`, `matrices.h`, `capture.h`, `blend.h`,
  `chains.h`, `world.h`, `palette.h`); making, setting up and retiring an object (`spawn.h`, `init.h`, `lifetime.h`); packed colours, collision
  flags, the hit that names an object, the distance between two spheres (`colour.h`, `flag.h`, `lookup.h`, `gap.h`). Each keeps its original's
  order of operations and is compared with the game's own code by a program in `tests/moby`, when the game's image is given.
- **collision**: a game's layout can name more objects to test after a cell's own (`extra_targets`), and can handle a hit itself, which
  then leaves no contact in the ring (`consume_contact`). The defaults are what the queries did.
- **logic**: the crate's timed flash writes its colour here, through the shared setter: a game's `flash()` is no longer called, and one that
  has to know gives `colour_written()`.
- **anim**: `pose_joints` leaves the pose alone for an override (or a channel's joint) that names no joint yet, address 0. It took it for
  joint 0 and turned the whole model by it; the original writes at address 0 and draws the model as it is. In RAC2 and RAC3 since 0.1.0.
- **tools/checks**: `games_compile.py` compiles RAC1 at `-O1`: at `-O0` one of its native VU1 programs takes more memory than the PC has.

## 0.1.35 (2026-12-28)

A corrective release on 0.1.30, made beside dev for RAC2 0.2.x only: it is 0.1.30 (0.1.25 with `<climits>`) with the one fix below, and
does **not** hold what 0.1.26 to 0.1.29 and 0.1.31 to 0.1.34 brought. No game on dev moves to it. RAC2 0.2.3 = 0.2.2 on this tag.

- **ps2** (group `iop`, both forms), **sound**: a spoken line whose place on the disc holds no VAG is a silent line of half a second. The play
  command answered 0, which the games take as "ask again": asked for again without end, and whoever stops all the sound waited for that
  line for ever, a freeze on a black screen (RAC2 #118, Joba's arena; the sound lost in the Insomniac Museum, RAC2 #42). It answers a
  handle, as the PS2's driver did, and the stream is started, held and over as any other. A line that is on the disc plays as before.
  The same change as in 0.1.31.

## 0.1.34 (2026-12-28)

A game can draw its own world into the GS's current frame, among the GS's draws, without the MRP (Deadlocked's native world); and the keys of
the question after a crash hold their choice. What a game has to call is opt-in.

**Moving a game from 0.1.33**: set `RAC_GAME_ENGINE_VERSION` and the `engine/` submodule to the new tag together; nothing a game calls
is renamed or removed. A game that does not turn `scene_frame()` on draws as with 0.1.33.

**Known, not settled in this release**:
- `scene_frame()` was run with Deadlocked on Linux and Vulkan only. On Windows this version was compiled with MinGW-w64, not run.
- with it on, Deadlocked's picture still differs from the GS's in places, most at the sides of an ultrawide view, and Catacrom at 32:9 and 2x
  still takes more than 16.7 ms a frame.

- **gs_gpu**: `GsDeviceExtras::scene_frame()` (false by default; `RAC_GS_SCENE_FRAME` says the header has it): a scene's marker (`kScene`) outside
  the MRP is drawn into the FRAME and ZBUF in force there, the widened view's margins included. `SceneTarget::z_max` is the largest Z of that
  buffer, and its `near_z` is 0: the game gives the GS's own depth.
- **scene**: `View::Depth::affine_reversed`, a GS's Z (scale + offset / depth) with the reversed comparison; `View::preserve_alpha`, the world and
  the objects leave the target's alpha as it is; `EffectRenderer::append`, more quads after `begin_frame`, between two draws of the GS.
- **level**: `WorldFrame::wind`, the wind kept with a frame's camera and list; `renderer()` of the particles' drawer.
- **safe_start**: the question's keys are no longer undone. Up is the first choice and Down the second (each was "the other one": told twice, or by
  a stick at its threshold, it went back), and the mouse selects a choice when it comes onto it, not at each movement while it rests there.

## 0.1.33 (2026-12-27)

A game that waits for the display no longer stops when its window is minimised or covered on Linux with X11; the ground close under the
camera in its right colours in the native world renderer; and what RAC1's Wii U port needs of the engine. What a game has to call is opt-in.

**Moving a game from 0.1.32**: set `RAC_GAME_ENGINE_VERSION` and the `engine/` submodule to the new tag together; nothing a game calls
is renamed or removed. A game that calls `wait_frame` should come here from 0.1.32: that release has the first fault below.

**Known, not settled in this release**:
- in full screen at 3840x2400 on Vulkan the wait for the display (0.1.32) still does not help; the delay there is 0.1.31's.
- the ground's cut at the near plane is checked on Direct3D 12 by its pictures, on two GPUs, without the debug layer.
- on Windows this version was compiled with MinGW-w64 only, not on a Windows machine.

- **scene**: the triangles the near plane cuts are cut before they are drawn, as the original cuts them (docs/native-level.md): the ground under
  the camera has its colours and fog, in place of up to 18 of 255 too dark (0.1.32). In RAC2's level 14 the pixels that differ from the
  game's own picture by more than 8 go from 20 to 25 % to 5 %, as many as RAC2's Classic draw has. The renderer has more shaders of its own
  (`rac_engine_scene_shaders` makes them). RAC2 is the only game whose picture can change today.
- **vk**: on Linux with X11 (and XWayland) and Mesa's drivers, a present that takes more than 100 ms to be shown no longer stops the game with
  "the graphics driver stopped the GPU's work" (0.1.32, in a game that waits for the display: docs/input-delay.md). Mesa says
  VK_ERROR_DEVICE_LOST there when a wait for a present runs out of time. `poll_presents` no longer forgets the presents not shown yet for the
  same reason.
- **ps2, the Wii U** (group `ee_memory`): `RAC_KNOB_EE_DIRECT_BASE`, the EE's RAM and scratchpad at a fixed place of the host's address
  space: an access is one load or store, nothing tested (docs/a5.md, "The direct form"). The game's port gives the memory and the handler of
  the processor's faults, and code under a journal says what it is about to write (`ee_journal_note`: nothing in every other form). 0, or
  unset: the same code as before.
- **ps2, the Wii U** (groups `iop`, rac1's form, and `movie`): `snd989_iop_tick_state_start` advances the state of the game's IOP on a thread
  of its own while the game's thread goes on; whatever reaches that IOP next waits for it, so the game reads what it would have read on one
  thread (`<PREFIX>WIIU_IOP_TICK_CORE`: its core, 0 by default, -1 none). The audio thread's wait for the mirror is coreinit's own event. The
  threads that read the streams and the movies may go to another core (`<PREFIX>WIIU_IO_CORE`, 2 by default, as before).
- **platform, the Wii U**: the files kept in memory (a level's sounds) stay kept: the EE memory's own 64 MB and their slack, committed at the
  start, passed for a custom level's session and turned them off until the program ended. New `coroutine_stack`, for a port's handler of the
  processor's faults.
- **ps2** (group `vu0`, all four games): a VU0 micro program stopped at 50 million steps says so on stderr, with its place, eight times at
  most. It was stopped in silence, and a game that waits seconds a call seems frozen. Nothing else changes.
- **scene**, the Wii U: the lists the culling keeps from call to call are `static thread_local`, so a build that defines `thread_local` away (an
  .rpx has no thread-local memory) compiles them and keeps them: there, one thread at a time culls. Every other build is the same.
- **facade** (`gpu_device.h`), **scene**: `Device::wrote(buffer, offset, size)`, which the world renderer and `FrameData` call after each write
  of a mapped buffer: a GPU that reads in another byte order than the CPU writes in turns the bytes over there (`gx2`, below). Empty for
  every other device, and last in the class, so the calls of the others stay where they were.
- **scene**: `WorldRenderer::change` and `prepare`, the CPU's part of `begin_frame` and `draw`, for a game that works a frame out on another
  thread before it draws it; `draw` takes what `prepare` made. Not called, the frame is made as before.
- **scene**: `WorldRenderer::near_first`, for a GPU whose time is its pixels': a list's opaque things and cutouts drawn from the nearest on
  (`DrawList::covering`), in bands of depth. A list it was not called on is drawn in the order it had.
- **facade** (`scene.h`), **scene**: plainer shapes for a level's ties and shrubs where they are small in the picture. `world_steps`
  (`world_steps.h`) makes up to eight of each from its mesh, with fewer of its own corners: no point of a shape, nor of its texture, is
  farther than a known error from where it was. A view that asks for them (`View::detail_error`, 0 by default) draws each thing in the
  plainest one whose error is under so much of a pixel at its depth. With no limit on the distances most of a level's triangles are in
  things two pixels wide: on RAC1's second Veldin half a pixel leaves 307,000 of 948,000 in the heaviest view. They may be given with the
  level or after it (`WorldRenderer::set_steps`), so a game can work them out while the level is played.
- **scene**, for a GPU whose time is its vertices': `WorldRenderer::set_still`, a vertex shader for what of a list is on its way to no other
  detail, from vertices of 16 bytes in place of 40 (`world_still.h`), each number in them the one there was. `gx2` has the shader
  (`world_still_vert`). Not called: as before. `WorldRenderer::Stats` tells the terrain's triangles and these apart.
- **gx2** (new, opt-in): `rac::gpu::Device` on the Wii U's GX2, for the native world renderer: built on CafeOS with
  `RAC_KNOB_GX2_GPU_DEVICE 1`, its header alone elsewhere. Its shaders: `tools/gx2/gx2_shaders.py`, or `rac_engine_scene_gx2_shaders` in a
  game's build. `tests/gx2` is a program for the console that looks at its pixels (docs/gpu-device.md, 6d).
- **ps2, the Wii U** (group `vu1`, rac1's form): a VU1 start finds its port from the fingerprints of the MPGs that filled the micro memory,
  taken as they are copied, and does not read that memory again (`<PREFIX>PERF_VU1_LOOKUP`: 1, the default; 2 checks every answer; 3
  compares the images, as before; 0 hashes them).
  `snd989_streams_in_step(true)`, for network play in step with another machine: the game's streams wait for their bytes where they
  need them. Those threads read the disc beside the game, so the step at which a scene's voice started followed the card's speed. A
  stream that a net reset puts back plays on from that same step, its voice made before the next sounds', as on the other hosts.

## 0.1.32 (2026-12-27)

With V-Sync on, less delay from the input to its picture; a question after a crash in place of a silent OpenGL; shared screens as good as
both sides choose, and one game chat for the games; what RAC2's levels showed against the game's own picture. What a game has to call is opt-in.

**Moving a game from 0.1.31**: set `RAC_GAME_ENGINE_VERSION` and the `engine/` submodule to the new tag together; nothing a game calls
today is renamed or removed. From 0.1.29, do what 0.1.31 below asks too.

**Known, not settled in this release**: in full screen at 3840x2400 on Vulkan the wait for the display (platform, below) does not help yet;
the delay there is 0.1.31's.

- **scene**, **level**: what drawing RAC2's levels showed against the game's own picture. Triangles the near plane cuts have their colours
  and fog across the thing, not straight across the screen; ties that add their picture to what is behind (`Surface::Add`), and those whose
  second picture takes the first's place (`ShineRange::replaces`); shrubs the game moves are followed and those it hides are not drawn; a
  chunk the near plane or the drawing area cuts is drawn in detail 0, also among what casts. RAC2 is the only game whose picture can
  change today. Level 14's floor is still up to 18 of 255 too dark.
- **gs**: `Hooks::scene_z`, the Z a scene's projection gives, for what the EE draws in 3D with it.
- **platform**, **vk** (opt-in): with V-Sync on the loop may wait for the display before it reads the input, with as few of the
  game's frames in the queue as keep it smooth: 1 or 2 at 60 Hz (docs/input-delay.md). A 60 Hz display showed each picture several refreshes late: in RAC2, on a laptop, 133 ms from the
  input to its picture, 50 with this (Direct3D 12: 99 and 50). New `rac/platform/frame_wait.h` (`FrameWait`), `frame_queue.h`, `present_statistics.h`,
  `queue_places.h`, `rac/vk/frame_wait_display.h`; `rac::vk` has
  `limits_queue`, `wait_frame`, `time_shown`, `take_shown_times`. A game that calls none of it presents as before. RAC1's Metal backend
  (`RAC_GAME_VK_APPLE_SOURCES`) defines those four when RAC1 takes it.
- **crash**, **safe_start** (new, opt-in): after a crash the next start asks whether to start normally or in safe mode, in place of
  `vk_safety`'s silent OpenGL at every start (docs/crash-reports.md, "The next start"). `crash::last_run()` tells a crash from a normal end:
  Alt+F4, the window's X and a log off are normal, also while loading. A game that calls neither is unchanged. RAC1 and RAC3 move to it in
  their own PRs; `vk_safety` stays until both have, then goes. RAC2 and Deadlocked never had `vk_safety`.
- **crash**: on Windows the crash message closes by its X, Escape and Alt+F4 too: it is an OK and Cancel box, as a Yes and No one takes none of
  them.
- **glyphs**: `Face::length` and `Face::write`, a line of free text in the games' lettering.
- **net**, **screen**: who shares a screen and who watches it choose how good it is (docs/screen-share.md, "Quality"): from 320x180 at 15
  pictures a second to 1280x720 at 30, or 60, and *Automatic*, which follows the size it is shown at, the line and the processor. It was
  480x270 at 15. Through the relay it is 480x270 at 10 at most, inside the same 384 kbit/s for everybody. `ScreenShare::share_as`,
  `watch_as`, `shown`, `upload_limit`, `sending`, `coming`; pictures are decoded on a thread of their own. A member with 0.1.29 plays, shares and
  watches as it did. A game reads the screen at the size `ScreenFeed::size` says and asks `claim` where it asked `due`; the old way
  still works, no better than before.
- **ui**: the game chat (`rac/ui/game_chat.h`, docs/game-chat.md), for every game: the players as tiles beside the game with their screens in
  them, one of them large, the choices and the settings line; and `rac/screen/place_vk.h`, `place_gl.h`, which put the finished picture in a part
  of the screen. It is in the `net` module; a game that does not use it is unchanged.

## 0.1.31 (2026-12-27)

A spoken line that is not on the disc no longer stops the sound, network play between players of different languages, what casts into
the sun's maps shared by the games, and the first block of the shared game logic. Everything a game has to call is opt-in.

**Moving a game from 0.1.29**: set `RAC_GAME_ENGINE_VERSION` and the `engine/` submodule to the new tag together; nothing a game
calls today is renamed or removed (`Waves::near`, which RAC1's dev calls, is `Waves::touches` and keeps its old name too, below). RAC3 and Deadlocked then run
`python3 engine/tools/rac_setup/game_files.py copy` once, so that their setup scripts read the engine's version from what was
unpacked (`tools/rac_setup`). The new `logic` module (below) is opt-in: a game that does not name it in `RAC_GAME_MODULES` builds as
before; the games' own PRs of the shared logic name it. RAC1, in the same PR that moves its pin: in
`PageMods::item` (`src/game/enhance/mods_menu.cpp`) set the item's `needs_game` to `!m.borrow_wait.empty()`, so that a mod waiting
for another game's textures says "Needs a game" (mods, below).

**Known, not settled in this release** (nothing changed for them yet):
- *The MRP's depth scale* (owner: the engine, with RAC2's thread). `gs_gpu/gs_core.cpp` takes the GS's w as 16 a world unit
  (`kMrpDepth / 16`, the ambient occlusion's `depth`); RAC2 found it is 32, from its levels' near plane, and fixes its sun's shadows on
  its own side (RAC2 PR 108, `mrp::depth_scale`). Changing the engine's number would halve MXAO's and HBAO's reach in RAC2's picture,
  which was judged as it is: it goes with a radius that keeps the look, and with RAC2's yes. RAC1 and RAC3 do not use this path;
  Deadlocked uses gs_gpu, but its Ambient Occlusion row is still a later one, never on: it has to take the right number when it comes.

- **level**, **scene**, **look**: what casts into the sun's maps, one code for the games (docs/native-level.md, "The sun's maps"). A game draws and
  poses only what its view takes, so shadows made from its draws came and went with the camera. `level/casters.h` draws a level's own
  geometry and its mobys into a game's maps, seen or not; `level/gc_casters.h` says which mobys the view leaves out and keeps the pose each was last
  drawn with (`MobyRules::wears`: a moby in another class's model); `level::moby_source` makes a class from a setup's packets, for all games;
  `scene/keep_casters.h` leaves out what no picture can tell; `scene/own_shadows.h` hides the game's own shadows while the sun's
  are drawn. It is RAC2's code (its PRs 104, 108 and 114), with its 487 test pictures the same byte for byte. With this release:
  RAC2 drops its copies; RAC3 casts through it in place of its own draws; RAC1 has its own way of keeping casters and changes nothing yet;
  Deadlocked draws no sun shadows. A game that does not call it is unchanged.
- **level**, **scene**: a map of the sun's may begin from one kept between frames, with what never moves of the level already in it
  (`LevelCaster::keep`, `scene/kept_map.h`; docs/native-level.md, "The kept maps"): the same map, without the level's triangles every frame.
  `Device::begin_depth` takes a `Depth` too. `scene_shader_ids` has one shader more, `cast_kept.frag`. Asked for by a game, by cascade; no game does
  yet, and without it nothing changes.
- **scene**: an instance with no `zone_groups` is hidden: `cull_casters` passes over it (a tie that a level's scripts hide one by one went on
  casting, 122 of them on Maktar), and `cull_world` too, also in a view without zones. `GcLevel` already marks them so.
- **build**: standard headers named where they are used, after `gs_core.cpp`'s `<climits>` (below): `<climits>` in Direct3D 12's
  device, and other standard names in the collision, look and sound code and in the tests, which a newer compiler's library may
  no longer bring in by itself. No change in what is built.
- **logic** (new, opt-in): the first block of the shared game logic, a crate's behaviour for three games (docs/shared-logic.md):
  `rac/logic/crate.h`, `crate_fields.h`, a view of a moby in `rac/moby/view.h`. Beside it, hooks a game may supply and need not:
  collision on a copy of the level tree and the game's own contact storage (`query_tree`, `query_stamp`, `pose_key`,
  `segment_vertices`; docs/shared-collision.md), `anim::pose_joints(job, out, work)`, `math::mem_copy_do_while`,
  `point_in_polygon_xy`, `spring_step_bound`, `pose_count` / `set_pose_count`. Without them the same code as before.
- **ui**: `rac/ui/sections.h`, a page of grids as data: each cell's box, the neighbour in a direction with the holes skipped, the
  way in from another grid (docs/menu-pointer.md). RAC2's weapon menus are its first user. Header only; a game that does not
  include it is unchanged.
- **ps2** (group `iop`, both forms: all four games), **sound**: a spoken line whose place on the disc holds no VAG is half a second of
  silence (one of Joba's in RAC2 is an AIFF file on the American disc). The play command answered 0, which the games take as "ask
  again": asked for again without end, and whoever stops all the sound waited for that line for ever (RAC2 #118, Joba's arena). It
  answers a handle, as the PS2's driver did, and the stream has started, has time left and is over as any other. A line that is on the
  disc plays as before; nothing to change in a game.
- **ps2** (group `iop`, rac1's form: RAC1): `snd989_own_line(lsn, own)` names the line to be heard in place of a stream's, for players of
  different languages in one session. Only what the speakers play takes it: the driver's answers and the state sent over the network stay the
  session's. Not called, nothing changes.
- **ps2** (group `iop`, rac3's form: RAC3, Deadlocked): `snd989_mirror_set_speed` and `snd989_mirror_left_out`, for a Game Speed over
  x1.00: 60 vsyncs a second reach the sound, so the music and the voices keep their pitch and tempo. Not called, nothing changes.
- **mods**: the Mods page's help begins with the mod's name, not its folder's, which a game's box cut when longer than a line; and a mod
  that lacks another game says "Needs a game" instead of "Needs setup" (docs/mods-menu.md). A game says so with `Mod::needs_game`, set
  by its `Config::check`, or `Item::needs_game` in a source of its own (RAC1's borrowed textures); without it the row is as before.
- **setup**: the shared setup reads the engine's version from the unpacked engine (docs/setup.md).
- **setup**: Vulkan's headers are asked for as well as its loader. On systems that pack them apart (Arch) a computer without the
  headers passed the check, and the build failed later.
- **gs_gpu**: `<climits>` included where `LONG_MAX` is used: some compilers' libraries do not bring it with the other headers.
- **net**: the relay (`rac-net-server --relay`) no longer tells a guest where another guest is: it introduces only the host and a
  guest, the two that talk directly. Nothing changes for players, of older versions too; whoever runs a relay rebuilds it.
  docs/online.md 9.15.
- **water**: rings far away on the water stay visible at a flat angle (`rac/look/water_glsl.h`; up to two more texture reads where a pixel
  covers over 0.05 units of water). With no waves the picture is as before. The waves' step is faster, with the same numbers.
  `Waves::near` is now `Waves::touches`, because `windows.h` defines `near` away. The old name still works where that header is not
  included first; a game moves to the new one when it can.
- **tools/checks**: `games_compile.py` compiles each game's dev against this checkout, with no disc, and says which game breaks and
  where (README.md, docs/branches.md). To run before a change to a public header lands in dev.

## 0.1.30 (2026-12-26)

A corrective release on 0.1.25, made beside dev for RAC2 0.2.x only: it holds older code than 0.1.29, so no game on dev moves
to it. RAC2 0.2.2 = 0.2.1 on this tag.

- **gs_gpu**: `<climits>` included in `gs_core.cpp`, where `LONG_MAX` is used: a newer compiler's library no longer brings it with the
  other headers, and RAC2 0.2.1 did not build there (launcher issue 37). Nothing else changes.

## 0.1.29 (2026-12-25)

0.1.27's network fixes brought back into dev, Direct3D 12's faster draws, the look's leather, glass and shared material slots,
and textures held once in the GS replica. Checked with the engine's tests, RAC1's and RAC3's short runs; RAC2 with the engine's
tests only.

- **net**: 0.1.27 (below), a release made beside dev, is merged. 0.1.28 was made without it.
- **vk** (Direct3D 12, `RAC_D3D12`): less work for the CPU at each draw: a descriptor set keeps its table, and root parameters, push
  constants, vertex and index buffers are set when they change (docs/d3d12.md, section 1). Fixed: with a ring full in a frame's
  middle the draws after it were lost until the renderer bound everything again. The upload ring full: more memory for that frame,
  no wait. New testing knob `<PREFIX>D3D12_RINGS`. Vulkan is not touched.
  A GPU chosen that cannot run Direct3D 12 is kept: the game starts Vulkan on it, where it took another GPU before.
- **look**: a moby's metal line may end with `leather <roughness> <strength>`: with the light per pixel on, the texture's dark
  texels of little colour (hide, straps, rubber) get a sheen broken up by the painted creases, the rest stays the line's metal. For one texture that holds fur,
  cloth and leather together. A line without it, or the light per pixel off: the same numbers in the table as before.
- **look**: a new material, `glass <strength> <roughness>`, for a moby's half-transparent texture: with the light per pixel on it
  reflects the sky and the ground, has the sun's glint and lets less through at grazing angles. The game calls `sh_glass` after
  `sh_material` in its mobys' shader; without the call, or with the light per pixel off, the texture stays as it was.
- **gs**: a texture that a game loads again at another address of the GS's memory is held once, in the replica and in the GPU's memory
  (docs/gs.md 16). RAC2 loads its textures into a ring of slots, and each slot kept a copy. `Gs::textures_held`: what the caches hold.
- **look**: `share_slots` (material_table.h): surfaces with the same type and numbers share one slot of the materials' table, so a
  level's limit is 254 different looks, no more 254 lines. A game takes it up on its own: its `list` goes to `fill_material_table`,
  its `slot` to the draws. Nothing changes for one that does not. `same_look` (look.h).

## 0.1.28 (2026-12-25)

Shared in this release: the shared look (sun, rays, shadows, water, FXAA, lettering and pad icons), the options' modules
(settings, bug fixes, progress, mods, crash reports, kept settings, PS2 card transfer, the earlier games' saves and discs),
screen sharing, audio output, Direct3D 12's draws, the GS caches' limits and the shared setup. Every new module is opt-in:
a game that changes nothing builds and plays as with 0.1.26.

- **tools/cook**: `textures.py` reads and writes RAC2's texture tables. They have the name and the version of the other games' and
  another layout, so `export` stopped with a Python error on every one of them. `textures.json` names the layout (`layout`); a folder
  exported before has none and stays what it was. A file that is not a table, or a damaged one, is refused in one line.
- **net**: who may join by address. A lobby's host answers an address on the internet only with `LobbyConfig::by_address`
  (new, false; `LobbyModel::set_by_address` while hosting), over IPv4 and IPv6; without it such a datagram gets no answer.
  Codes, the online list and the home network work as before, with players of 0.1.25 and 0.1.26 too. **What changes for a
  player**: a host who forwarded a port by hand to be joined by address turns it on; a game needs a row for it.
  `LobbyEnd::ask_for_code`: joining an address on the internet, nothing answered. `EndpointConfig::hear`: whom a listening
  endpoint hears (unset: everybody, as before; rac-net-server too). `UdpTransport::at_home`. docs/online.md 9.34.

The sun's shadows and rays shared: RAC1's, for RAC1 and RAC2.
- **look**: new headers `sun.h`, `cascades.h`, `rays.h`, `shadow_glsl.h`, transcribed from RAC1 (docs/graphics.md, G1b-2 and G4-1). `glsl.h`: the rays'
  mask takes a game's own test of the sky, `RAC_LOOK_RAYS_NEAR`; without it nothing changes. `LookGlsl.cmake` writes the bodies of
  every `*glsl.h`.
- **gs_gpu**: `set_sun_rays`, `set_sun_shadows`, `Hooks::look_view` and the marker `kLookMark`; `GsDevice::sun_rays`, `sun_shadows`,
  `casters_forget` (defaults: nothing drawn). Off, the default: the same draws as before.
- **screen**, **net**: the players' screens shown to each other (docs/screen-share.md): `rac/screen/codec.h`, a small video codec for
  a network that loses packets; `rac/screen/windows.h`, the windows they are shown in; `rac/screen/grab_vk.h` and `grab_gl.h`, the
  finished picture read without waiting for the GPU; `rac/net/screen_share.h`, who shares and who watches, with limits for the relay
  and the host. Capability `engine.screen`, never required: a build without it joins and plays as before. A game that does not use
  it changes nothing.
- **water** (new, opt-in): water that reacts (docs/water.md). `Waves`: a square of heights around the view moved by the wave equation,
  one step a game tick; `Surface`: how high a game's own water stands; `Bodies`: what moves through it, a wake from what walks, a ring
  from what falls in or shoots through. No graphics, and drawing only: no simulation may read it. tests/water.
- **look**: `rac/look/water_glsl.h` (`kMatWaves`), the waves on the shared materials' water: their slope in its ripples, what lies
  under bent through them (index 1.33), the water less clear at a flat angle, light on their crests
  and foam where they are steep, so that dark water shows them too. Only in a shader that defines `RAC_LOOK_WAVES`; without
  it the materials' text compiles to what it did (RAC1: 51 of its 55 Vulkan shaders the same, byte for byte; the other four are the
  seas', which define it).

## 0.1.27 (2026-12-24)

The net module alone, on top of 0.1.26: who may join by address, the places of a session, removed players.

- **net**: who may join by address. A lobby's host answers an address on the internet only with `LobbyConfig::by_address`
  (new, false; `LobbyModel::set_by_address` while hosting), over IPv4 and IPv6; without it such a datagram gets no answer.
  Codes, the online list and the home network work as before, with players of 0.1.25 and 0.1.26 too. **What changes for a
  player**: a host who forwarded a port by hand to be joined by address turns it on; a game needs a row for it.
  `LobbyEnd::ask_for_code`: joining an address on the internet, nothing answered. `EndpointConfig::hear`: whom a listening
  endpoint hears (unset: everybody, as before; rac-net-server too). `UdpTransport::at_home`. docs/online.md 9.34.
- **net**: the places of a session. A connection takes a player's place when it joins, not before
  (`EndpointConfig::spare_peers`). In a game on the online list (`Session::set_listed`, called by GameLobby) a second machine
  from one address is told "full" where that address would have more than half of the places. A relay counts a session's
  guests by address too (`RelayConfig::max_per_source_in_session`, 16 of 64). `Address::network`, `Transport::source`.
- **net**: a player removed in the lobby (`LobbyModel::kick`, `Session::kick(member, true)`) stays out for ten minutes.
  **What changes for a player**: others behind the same router cannot come in meanwhile (those already in stay). A machine
  the game itself drops may come back, as before.
- **net**: names, and a chat log's title, are cut between characters. Chat and Presence send their whole table to a member at
  most once a second. A relayed peer silent for a minute is forgotten.
- Nothing changes on the wire: plays with 0.1.24, 0.1.25 and 0.1.26 (`rac-net-play`, both ways, lockstep and rollback).
  `net_fuzz_readers`: the readers on made-up bytes.

## 0.1.26 (2026-12-24)

The game's own check of the other side, with the reason of a refusal.

- **net**: `EndpointConfig::vet` and `LobbyConfig::vet` (passed through `session_config`): the game's check of the other
  side's Hello on both sides of a connection that negotiated: a host's before it accepts a guest (refused with
  `Reason::kRejected` and the vet's text as the detail), a guest's when the host's ACCEPT arrives (the connection dropped
  the same way). Empty: nothing changes. RAC1 uses it to keep PAL 1.00 and PAL 2.00 apart outside Separate (both are
  "other" to the handshake). tests/net/test_endpoint.cpp: both sides.
- The five descriptions' objects against 0.1.25: RAC2's and Deadlocked's the same, byte for byte; RAC1's (Linux and
  Windows) and RAC3's differ only in the net module and ui/mp.cpp (the configs' layout).

## 0.1.25 (2026-12-23)

The occlusion's bodies shared with RAC2, ghosts on the GPU, and the fold on several processes.

- **look**: the occlusion's bodies (MXAO, and SSAO, SSAO+, HBAO, GTAO) take a game's view through hooks (docs/graphics.md,
  G1b-1): its own rays and distance, its sky, its depth's taps, the reach on the screen, the output. Without them nothing
  changes: RAC1's 48 Vulkan shaders and its OpenGL occlusion compile to the same SPIR-V. `rac_engine_look_glsl(<var>)`
  writes the bodies as files for a game's glslc (`-I`).
- **look**: `rac/look/params.h`, the occlusion shaders' numbers (`AoShader`, `ao_tuning`: each mode's reach, strength, bias), one
  place for every game.
- **gs_gpu**: the MRP's occlusion takes the other modes (`GsAo::shader`, `RAC_ENV(AO)` 3..6: SSAO, SSAO+, HBAO, GTAO, tuned by
  `ao_tuning`) and the mobys' share (`kGsPipeMoby` on a moby's draws, `GsAo::moby` from `RAC_ENV(AO_MOBY)`, both only on a device
  whose `caps().ao_marks` is set). Unset, nothing changes: RAC2's MXAO pictures the same, byte for byte. The engine's own GS device
  (the facade) draws MXAO only.
- **gs_gpu** (behind the extras, `ex_ != nullptr && !mrp_`): ghosts (docs/gs.md 6.1): a replaced CT32 target stays on the
  GPU and only the pages a read of the memory needs come back (`RAC_ENV("GPU_GHOSTS")=0`: as before); a texture a live
  target holds no longer reads a ghost back; `rewiden` uploads only the rows the moved pages do not cover. Without extras
  nothing changes (RAC2's core).
- **gs_emu** (rac3 form): `Gs::set_state_only(bool)`, off by default; `gif_state_only` now puts back the mode it found.
- **tools/codegen**: `fold_levels.py --jobs`: the fold on several processes (forked on Linux, spawned on Windows): 7.5 minutes to
  2.5, the same 60 fold files byte for byte. The codegen's fingerprint changes: a game regenerates once when it moves to this tag.
- Checked: RAC2 with and without the ghosts (tours boot, 1, 4, 22 at AO 1 and 0: 34 pictures the same, the traces the same);
  RAC1's 48 Vulkan shaders the same SPIR-V; tests/gs (G2), tests/facade, tests/ps2, tests/scene, model_light, the facade's
  shaders from RAC2's dev and from its feat/look-ao. Deadlocked's gate on the engine core (boot, 11 levels, the VU self-check: as its own core; level 8 within the
  accepted rounding), and the same RAM with gs_emu's state-only mode on and off.

## 0.1.24 (2026-12-23)

The light of a model per pixel.

- **scene** (new, opt-in): `scene/shaders/model_light.glsl`, a model's lights (up to three directional ones, their wrap, the
  ambient; with and without the key light) on one normal, and the choice of the smooth normal over the face's: the text a game puts in
  its own shaders (docs/pixel-light.md). RAC1's Per-Pixel Lighting uses it; a game that does not read it changes in nothing.
- Checked: tests/scene (the new model_light_test beside the others), tests/ps2.

## 0.1.23 (2026-12-23)

A fix for Deadlocked's debug prints.

- **ps2**: a byte or halfword load or store at a hardware register's address no longer ends the program ("Pointer
  resolution out of bounds"): a store to the EE's SIO transmit register 0x1000f180 (the kernel's kputchar, a game's debug
  print) goes to stderr, any other is said (the first 16) and dropped; a load reads its part of the register's word.
  Deadlocked's level 2 ended this way on 22/12 (a print through 0x128310). Only accesses that used to throw change.
- Reviewed: only the out-of-line path changes (`rd_slow` / `wr_slow`, the byte and halfword accesses past the RAM's inline
  path), so the common store costs the same; there, after the scratchpad, `is_hw` is tested before the throwing lookup.
  Checked: tests/ps2. docs/skins.md: Pseudo-Rivet's recipe.

## 0.1.22 (2026-12-23)

Skins: a colour matrix per region.

- **skin**: a recolour may give `matrix`, 12 numbers from -16 to 16 (three rows: the red, green and blue factors and a
  constant), in place of hue, sat, value and colour (refused beside them, as a NaN is); files without one read as before.
  `tools/skin/make_recipe.py --mask` fits it per region from an edited texture; docs/skins.md: diff recipes are never published.
- Checked: tests/skin with gcc and clang, test_make_recipe.py, the engine's other standalone suites.

## 0.1.21 (2026-12-23)

The GS device's extras for Deadlocked (its own core stays its default until the engine core is as fast).

- **gs_gpu**: `GsDeviceExtras` (gs_device_extras.h), a game device's additions handed to the core beside it
  (`create_gs_core(device, extras, error)`): the widened view's margins, a target retaken at another width kept on the GPU and
  the depth read as colour; behind the same gate for now, T8H textures in a frame and FBMSK inside a channel (docs/gs.md 6.1). Null, the other overload: the core as before (rac2's objects: only gs_core's
  changes; its tours on the release's tip). Behind the same gate, a mipmapped primitive's base read from the memory and a T8H
  texture's CLUT in a target found as a T8's.
- **gs**: `Gs::set_absent_levels` (off by default): a mip level not streamed in, its base 0, stood in for by the next level
  (`TexImage::absent`), drawn by the core from its own pixels (docs/gs.md 6.1). rac2's drawing as before; the replica's
  objects change (a field and a branch).
- Checked: RAC2 dev 4f7c358 on 0.1.20 and on this: tours boot, 1, 2, 4, 22, the same traces and the same 21 pictures; the
  Deadlocked thread's gate.

## 0.1.20 (2026-12-22)

Fur for RAC1's Ratchet.

- **fur** (new, opt-in): short fur over a skinned model, shells with the hairs from a repeated volume (docs/fur.md). RAC1's Ratchet uses it.
  Plain C++ and GLSL strings (no graphics API, no game header); a game without `fur` in RAC_GAME_MODULES builds none of it.
- Checked: tests/fur (clang and gcc), the engine's other standalone suites (18 of them).

## 0.1.19 (2026-12-22)

Codex's networking for RAC1's online play (branch feat/net-player-protection), all opt-in: no other game changes.

- **net**: explicit admission with link generations, bounded transfers and reversible strict page imports; a session leader
  may dismiss one peer without closing room zero; per-recipient reports of a failed reliable broadcast; unanimous decisions
  keyed by stream sequence and tick (travel, destination); tick-based invitations with a fixed set of eligible players;
  scene authority apart from its audience, one actor and audience across a multi-object interaction; player contacts
  sampled before shared trigger effects, in player order; a trail of settled poses for a safe respawn.
- **ps2**: private GS snapshots shared across forms (a private menu over live play), RAC1's GS pages and pending transfer
  exchanged between them; local playback mode on the listening mirror.
- Tests: tests/net (consent, pad latency, lockstep pacing at three RTTs, 1,000 recycled room streams), gs_snapshot_test.

## 0.1.18 (2026-12-22)

The enhanced graphics into the engine: the plan, and its first step.

- **look** (new, opt-in, header-only): `rac/look/glsl.h`, the GLSL bodies of the ambient occlusion's modes, its blurs and the
  sun's rays, once (docs/graphics.md, G1a), from rac1's two copies; `look_glsl.py` for a game's Python shader generator.
  docs/graphics.md: the plan for the enhanced graphics in the engine (G1 to G7).
- Checked in RAC1 (branch feat/look): its 44 Vulkan shaders compile to the same SPIR-V; 18 pictures on level 1 (OpenGL and
  Vulkan, SSAO, GTAO and MXAO, Sun Rays High) the same pixels as before. No other game names the module.

## 0.1.17 (2026-12-22)

RAC2's menus at the window's resolution over a frozen scene (Codex's work on RAC2's HD menus, fonts and icons).

- **gs_gpu** (`Hooks::starts_ui_pass`, new, false by default): a game can mark a 2D pass drawn over a complete uploaded
  background (a paused or frozen picture); that frame buffer's MRP target is then made at the window's resolution, not
  the Render Resolution, until 3D is drawn into it again, and the frozen picture is scaled into the new target once
  (docs/gs-paused-frames.md). `RAC2_MRP_RT_SCALE` (the game's `MRP_RT_SCALE`) set keeps the old intermediate.
- A game whose hook never answers true draws exactly as before: every new path waits on a UI pass having started
  (`ui_source`, `ui_seen_`). RAC3 and Deadlocked do not set the hook.
- Checked: RAC2 dev with the hook (unit tests, the HD menu tours, its memory card tours).

## 0.1.16 (2026-12-22)

True black for OLED screens.

- **vk**, **d3d12** (`scaled_scene_begin`): the render-scale target cleared to black (0, 0, 0), not a dark navy (0.02, 0.02,
  0.04): RAC1's in-game black was lit on an OLED. Only RAC1 calls it today (RAC3 builds the file and never calls it).
- Checked in RAC1 (with its own clear made black, rac1 fix/true-black), a 4:3 picture in a 1280x720 window, before and
  after, 4 shots each: OpenGL, the bars' 230,400 pixels went from (5, 5, 10) to (0, 0, 0) and nothing else changed;
  Vulkan at 75 % render scale, the same, plus the picture's two edge columns a side, where the upscale blends in the
  clear colour, darker by 9 at most.

## 0.1.15 (2026-12-22)

A time limit for the mods' WebAssembly (docs/modding.md, section 5).

- **script** (new): `rac/script/wasm_meter.h` puts a step counter into a module when it loads (wasm3 has none): every function
  and every loop takes its cost from an exported i64 global and traps below zero. `WasmPlugin::load` takes `Limits` (the
  mod's name, the stack, `steps_per_call` 2,000,000, `steps_at_load` 20,000,000); a call that runs out fails, the plugin is
  then off (`off()`, every call refused, the error naming the mod); `steps_used()`. The count is the same on every machine:
  online, every peer turns the mod off at the same call. A module that names the counter, or one the host cannot read whole,
  is refused. The old `load(wasm, services, stack_bytes)` takes the default limits.
- Its cost in wasm3: about +80 % in a 6-instruction loop, less in longer ones.
- Checked: tests/script with ASan and UBSan on the host (`-DSANITIZE=ON`): malformed and hostile modules built by hand, the
  test mod cut at every length and changed at random 3000 times (1204 of those still loaded and ran within their steps),
  the test mod's callbacks at 210 steps at most (0.01 % of the limit), an endless loop stopped at the same step on every run,
  endless recursion an ordinary trap. No game builds `script`, so no game object changes; no game's pin moves.

## 0.1.14 (2026-12-22)

The debug menu's Profiler tab moves into the engine: one copy instead of three.

- **profiler_view** (new module, opt-in): `rac/profiler/view/profiler_view.h`, namespace `rac::prof::view`: `tab()`,
  `overlay()`, `overlay_wanted()`, drawn with the game's Dear ImGui (its target `imgui`, linked by name). It was each game's
  `src/_devtools/dev_profiler.cpp` (rac1's, rac3's copy of it, rac2's version with its lanes): built with the game's zones, it
  draws rac2's lanes with `RAC_PROF_LANES` and rac1's and rac3's main thread and workers without. What else differed is in
  `Options` (the window's first size, the pacing's name, the short bottleneck lines, the GL object count, the GPU lanes' names,
  the lane drawn in the graph). `<prefix>PROFILER_OVERLAY=1` and the export names (`rac2_profile_<date>.csv`) stay each game's.
- RAC2 takes it first. RAC3 and RAC1 keep their own copy for now and move when their open work is in.
- Checked: the view compiles with rac1's (Linux, Windows), rac3's and rac2's descriptions without a warning; rac2-native builds
  with it; every other engine object of the five builds (rac1 Linux and Windows, rac2, rac3, Deadlocked) is the same as 0.1.13's.

## 0.1.13 (2026-12-22)

The engine's findings of the code audit of 2026-12-22. Nothing changes while all goes well; what changes is what a failure does.

- **memcard** (fix): a save the host cannot write (a full disk, a folder it may not write) is answered to the game as a failed
  write (sceMcWrite -5), not as saved; the card keeps what the file still holds, and a file or directory the host cannot make is
  not made. A name with `\` or `:` (a path of the host's own on Windows) is refused. RAC3 and Deadlocked.
- **platform** (fix): `write_file_replace` puts the bytes on the disk (`sync_file`: fsync, F_FULLFSYNC on macOS, _commit on
  Windows) before the rename, so a power cut soon after a save keeps it. Saves and the input bindings of every game.
- **gpu_vk** (fix): a refused vkQueueSubmit is not waited on (its fence never signalled: the game froze); a failed wait ends the
  slot. RAC2.
- **vk** (fix): frame data with no video memory left is a null range (said once) and the image upload skips it, instead of a copy
  into a null pointer.
- **content, skin** (fix): `ContentFs::mounts()` returns a copy taken under the lock; a skin scan makes a new list beside the old
  ones, so a reader on another thread never sees it change under it. `mounts()` now returns by value.
- **ee_memory** (fix): the boot ELF's segment is checked against the RAM with no sum that can wrap (a damaged file).
- **net/chat_archive** (fix): a server that opens chat logs and refuses every line is asked again after the usual wait, not every
  frame.
- **cook** (fix): a build word whose value holds its key no longer loops; `tools/cook/models.py` refuses a glTF buffer or image
  outside the model's folder.
- Not yet: a time limit for the WASM plugins (wasm3 has none to give; it needs a design of its own).
- Checked: tests/ps2 (the card's failures), tests/net, tests/content, tests/skin, tests/cook, the Vulkan device's self-test; the
  engine objects of all four games build (Linux clang, RAC1 on Windows too), and only the files above differ from 0.1.12's.

## 0.1.12 (2026-12-22)

A game's compiled engine is the same; what changes is the code `tools/codegen/mips2cpp.py` generates, when a game generates it again.

- **codegen** (fix): a generated function that writes sp from a register (an alloca, `subu sp,sp,v0`, and its end, `move sp,s8`)
  moves the EE stack's top with it (`ee_stack_set`, rac/ps2/ee_common.h), so a callee's frame no longer lands in, and clears, the
  block the function made; the top is put back at each return. An sp far from this stack (the scratchpad's, 0x70003ff0) is left
  alone. RAC3: about 600 such writes in every level and the front end (Vid-Comic 2's laser beams drawn to the world's origin);
  it takes the fix when it generates its code again.
- Deadlocked: one function of its generated boot code has it (0x123b40, `subu sp,sp,v1` .. `move sp,s8`); it changes when its code
  is generated again, nothing needs it now. RAC1 and RAC2 do not generate their code with this tool.
- Checked: the engine objects of all four games' descriptions (Linux clang, RAC1 on Windows too) are the same bytes as 0.1.11's.

## 0.1.11 (2026-12-22)

No game must change but its pin.

- **math**: RAC1's and RAC2's overlay helpers: `mat_to_quat`, `quat_from_axis_sin`, `quat_rotate_product`,
  `Trig<P>::quat_axis_angle`, `Trig<P>::vec_rotate_axis` (docs/shared-math.md); RAC2's against its disc's code, none differs.
- Checked against 0.1.10: on Linux (clang) the engine objects of all four games' descriptions and on Windows (clang and
  MinGW-w64) RAC1's are the same bytes, but trig.cpp's in the games with the math module (RAC2, RAC3, Deadlocked): its old
  functions the same instructions, only the new ones added. tests/math: the four games' hashes, RAC2's new one recorded
  against its disc.

## 0.1.10 (2026-12-21)

No game must change but its pin; the option shows once the game has a row for it.

- **ui**, **input**: the option Mouse in Menus (On by default): `Pointer::set_enabled` and `Bindings::menu_mouse`, a line of
  controls.txt (a file without it: On). Off, `Pointer::active()` stays false and a game that follows it leaves its menus to
  the pad and the keyboard, the mouse as before `rac::ui`. The row is each game's. tests/ui.
- **net** (`udp.cpp`), the Wii U only: the socket's buffers the largest the console takes (it refuses a size past its limit and
  kept its small default). Every PC object of the file is the same bytes (gcc, clang, MinGW-w64).

## 0.1.9 (2026-12-21)

No game must change but its pin; the new calls are there for a game that uses them.

- **gs_gpu**: a paused frame kept at the render resolution ([docs/gs-paused-frames.md](docs/gs-paused-frames.md)).
  `Backend::vsync_capture` gives the game the picture shown, at its own size, for a menu drawn over it. The full-resolution
  copy of a target the game reads back is the target's own now, and `Hooks::preserve_scaled_store` (off by default) keeps
  one on the scaled replica too. RAC2 uses both.
- **content**: `files_under` names a mod's files lexically below its folder (`fs::relative` went through
  `weakly_canonical`, which fails on the Wii U's SD card: the names came out empty, and no mod stamped on a PC matched
  there). The names, and so the stamps, are the same on the PC.
- **ps2** (group memcard): `mc_card_show_folder`, a folder of another place shown on the inserted card, never written back and
  taking none of its room: a game's look for another game's saves (RAC3 for RAC1's). A game that does not call it sees no
  change; memcard.cpp's is the only PC object that differs. tests/ps2.
- **net** (`https.cpp`), rac1's Wii U only: with `RAC_NET_WIIU_CURL` the HTTPS client runs over the libcurl the game links,
  the certificates from `RAC_NET_CA_FILE` (default `cacert.pem`). Every PC object of the file is the same bytes (gcc, clang,
  MinGW-w64).

## 0.1.8 (2026-12-20)

No game must change but its pin; the new header is there for a game that uses it.

- **ui**: `rac/ui/focus.h`, `FocusHold`: Pause on Focus Loss, held only once the window has had the focus (on Wayland a game
  held before its first focus never showed: RAC3, 2026-12-20). The option is each game's, Off by default. tests/ui.

## 0.1.7 (2026-12-20)

No game must change but its pin; the new module is opt-in.

- **world** (new, opt-in): the games' shared world, phase 1 ([docs/world.md](docs/world.md)): `rac::world::Facts`, the
  game's save rows harvested each frame and written back (the save row and the loaded level's working copy, then the
  game's `on_fact_live`), and `world_net.h`, the store over a session.
- **net**: Progress's rules `kLast` (the last write, in the host's order) and `kBits` (bits set and cleared by mask), for
  state that goes back; `kOr` and `kMax` unchanged.
- **iop (rac1), the Wii U**: the network's sound table goes over as the PS2's bytes on every host (`rac/io/le_bytes.h`:
  `kHostBigEndian`, `swap_words32`), and a net reset's streams take their bytes from the stream cache.
- Checked against 0.1.6, on Linux (clang) the engine objects of all four games' descriptions and on Windows (clang and
  MinGW-w64) RAC1's: every object the same bytes but progress.cpp's (the new rules; RAC1 and RAC3, the games with the net
  module). The sound branch alone changes no PC object. tests/net 30 of 30 under ASan and UBSan.

## 0.1.6 (2026-12-20)

No game must change but its pin; the new parts are there for a game that uses them.

- **core**: `rac/core/players.h`, the players this frame (count, present, down, team, hero poses, cameras), `LocalPlayers`
  and a sound's two ears, `nearest_present` (the session's, the same on every machine) and `nearest_local` (this
  machine's); `rac::game::Players`; net/coop.h converts its 1-based players to `PlayerId` (docs/online-n0.md 3a).
- **net**: `ChatArchive`, the host's optional copy of the chat on a RAC Native Network server that keeps chat logs
  (docs/net-game.md); the [multiplayer pages' models](docs/mp-ui.md), `rac/ui/mp.h`, built with the net module: game
  lists, rooms, chat pane, pad keyboard, toasts.
- **net, the Wii U**: a join's pages between the Wii U and a PC: EE memory there is host-native 32-bit words, the wire the
  PS2's bytes; each page's words swapped going out and coming in, and its hash reads the doubleword's halves as a PC does
  (0.1.5's byte swap read them in the wrong order).
- Checked against 0.1.5, on Linux (clang) the engine objects of all four games' descriptions and on Windows (clang and
  MinGW-w64) RAC1's: every object the same bytes; new only chat_archive and mp (games with the net module). tests/net
  29 of 29 under ASan and UBSan.

## 0.1.5 (2026-12-20)

No game must change but its pin. Only the Wii U's code changes (under `__WIIU__`): on the PC the objects are the same bytes
as 0.1.4's (lobby, game_lobby and state_sync compiled for Linux and Windows).

- **net, the Wii U**: it hosts on the LAN and by address only: `LobbyModel::host` drops `relay`, `GameLobby` never publishes
  on the online list (docs/online.md 9.32). Joining a PC's game through the list or a relay is still allowed.
- **net, the Wii U**: a state page's hash reads its words little-endian, as a PC does: the same page gives the same hash on
  both, so no false desync between them.

## 0.1.4 (2026-12-20)

No game must change but its pin; RAC1's join uses the new call.

- **net**: packed state pages at a join (`engine.state_pack`, rac/net/state_pack.h, `state_pages_block_packed`,
  `Session::state_pack_with`; docs/online.md 9.23): the engine's own small LZ codec (no dependency), each page framed alone
  and raw where packing does not shrink it, negotiated in the Hello, raw pages to a peer without it. A game that does not
  call it is unchanged but for one more capability in its Hello. Novalis's pages: 1916 KB to 834 KB.
- Checked: tests/net's 27 under ASan and UBSan; the unpacker under 200,000 mutated and random inputs (ASan, UBSan), never
  outside its buffers. Only the net module's files change.

## 0.1.3 (2026-12-20)

No game must change but its pin.

- **ps2, platform**: where a bad EE address was met is kept (return addresses only, at the four places that throw for it) and
  printed when that error leaves the EE thread, with the error's text: the host's own trace starts at the rethrow and had lost
  it. New `rac::platform::capture_backtrace` / `print_backtrace_frames` (POSIX, Windows; nothing on the Wii U). No change to
  the simulation.
- **The Wii U** (RAC1's port; under `__WIIU__` / CafeOS, nothing elsewhere): load_prof's memory in use; a mod's inputs stamp
  with each file's size little-endian; 0.1.2's Wii U parts compile (rumble, disc header words, the stream's env and reverb,
  edit_link); the network: IPv4 sockets, no libdl, and random bytes from a jitter-seeded BLAKE2b pool, as there is no system
  source (docs/online.md 9.32: a Wii U hosts only LAN and local games).
- Checked against 0.1.2, on Linux (clang) the engine objects of all four games' descriptions and on Windows (clang and
  MinGW-w64) RAC1's: the same bytes except ee_memory, ee_thread and the platform file, the backtrace's; the Wii U commits
  alone change no PC object.

## 0.1.2 (2026-12-20)

The Wii U (RAC1's port), from the branch port/wiiu: nothing changes on the other hosts. The games on Linux, Windows and macOS
need no change but their pin.

- **Platform**: the Wii U (Cafe OS through wut, `CMAKE_SYSTEM_NAME CafeOS`): platform_wiiu.cpp, the coroutine's switch on
  32-bit PowerPC (coroutine_ppc.S), the slow storage's helpers (keep_in_memory, read_kept, read_packed: inline no-ops
  elsewhere), the GamePad's motor (rumble), the profiler's thread flags without thread-local storage, the jobs' FPSCR.
- **PS2 runtime** (ps2, RAC1's forms disc, iop, vu1 and movie): the Wii U's disc reads, its stream audio and VU1 parts, the FPU
  mode and SIMD shim; movie: a built-in MPEG-2 decoder (mpeg2_dec.h) behind `RAC_KNOB_MOVIE_DECODER 2`.
- Checked: on Linux the four games' engine objects byte-identical to 0.1.1's (the Wii U port's check); on Windows (clang and
  MinGW-w64, RAC1's toolchain and modules) the 74 engine objects byte-identical to 0.1.1's.

## 0.1.1 (2026-12-19)

A fix alone (no game has to change but its pin).

- **Sound** (ps2 iop forms rac1 and rac3, so also RAC2's and Deadlocked's): a stream held while the mirror plays alone (the
  catch-up, `<PREFIX>MIRROR_CATCHUP`) has its voices' volume at 0 too, sliding there over the voices' smoothing (1/120 s), and
  back from 0 when it plays again. At pitch 0 alone a voice played its last sample on: a stall was a level in the output (RAC3's
  Florana stall up to 2940, RAC1's co-op guest RMS 1636). Now RAC3 is back at its no-hold baseline (music loop gap still closed)
  and RAC1's guest stall is at RMS 168 with no level. RAC1's catch-up stays off by default. Test: tests/sound/hold.sh.

## 0.1.0 (2026-12-19)

The first release: the engine as the four ports use it on this day, with every fix made until now. Not complete (1.0 is
the goal); what follows is what it holds.

Pinned by: RAC1 `dev`, RAC2 `native/1.0`, RAC3 `wip/shared-code`, Deadlocked `native/engine` (until this day they pinned
four different commits: RAC1 2ef0dff, RAC2 eb4d00c, RAC3 477194c, Deadlocked 86a670a, all contained here).

- **Base**: core (the game's description, env prefix, views and players), platform, io, jobs, profiler with lanes, verify,
  audio, pad (DualSense, rumble, Bluetooth on Windows), input.
- **GPU**: vk (device context, safety net, GPU choice integrated/discrete), the `rac::gpu::Device` facade on Vulkan and on
  Metal (mtl), gs and gs_gpu (the GS replica, the MRP renderer, ties, tfrags, AO).
- **PS2 runtime** (ps2): the A4/A5 chain, EE memory, FPU, interpreter, VU0/VU1 forms, SIF, IOP, movie, disc, the shared
  sound driver mirror (989snd) with its streams held while a player plays alone (the catch-up variant is off by default).
- **Game parts**: level (incl. the ties' own cutout for RAC2), scene, moby, anim, collision, content, formats, math, sound,
  movie, skin, script.
- **Controls** (control): the movement and aiming styles (Modern), remap, Lock-Strafe Mode with mouse angles, Aim Height.
- **Menus** (ui): `rac::ui`, the mouse pointer in menus (RAC1, RAC2, Deadlocked).
- **Online** (net): sessions, join, chat, the Directory client of rac-native-network, the pacing fix.
- **Edit and mods** (edit): the edit mode's engine side.

Left out on purpose (still on their own branches): design/modding's later steps, agy/* (Detail Layers and materials, under
review), tools/smoke, the Wii U platform branches.
