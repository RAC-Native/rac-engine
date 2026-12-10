# The profiler with lanes (DESIGN 12.8, 12.9)

Design only, 2026-12-10. This is the step after stage A: it comes before `rac::net`, and A5's convergence continues
alongside it. `rac::profiler` gains a model of **lanes** (one per host thread that has stages). Three things must come out
of that one model unchanged:
- rac1's and rac3's frame profiler, which the engine has had since A2;
- rac2's profiler, a third design that rac2 keeps until then (DESIGN 12.8);
- Deadlocked's, later.

The work goes in five steps, L1 to L5. In each step the games already on `rac::prof` produce the same numbers, which a replay
test proves (below).

## 1. What each has today

| | rac1 / rac3 (`rac::prof`, engine) | rac2 (`rac2::prof`, src/profiler) |
|---|---|---|
| Threads with stages | **Main thread.** Its stages make up the frame. The **game thread** has its own stack (`game_thread_attach`) and its stages add to the frame while the main thread waits. **Workers** record busy time per job (`Job`), not stages. | **Six lanes:** main, game, VU, GS, draw, audio. Every stage belongs to one lane (`StageInfo::lane`). A lane's stages add up to its busy time plus its waits. |
| Zones | Token: `int z = begin(s)` … `end(z)`, plus RAII `Zone`. | No token: `zone_begin(s)` / `zone_end()` on the calling thread's stack, RAII `Zone`, and `Phases` (consecutive zones with `to()`). |
| Self time | Yes: a nested zone counts only in its own stage. | Yes, per lane. |
| GPU | **The engine queries.** Timestamps go around GPU-flagged stages through `GpuApi` (Vulkan) or GL queries, read back later. Gives per-stage GPU time, busy and span. | **The game pushes.** `gpu_time(GpuLane, begin, end, submit)` for each command buffer, after its fence. GPU lanes are the GS's and the window's. |
| Game frames | `frame_steps(n)` per host frame. FRAME_ACCOUNT adds `frame_hold` and `frame_picture`. | `vsync_mark()` on the game thread, counted in the host frame where it ends, plus `vsyncs()`. |
| Bottleneck | `Bound`: Gpu, MainThread, the game's own (zones.def), GameThread, Cap. | The busiest lane, or the GPU. |
| Extras | Workers' parts, counters, split gap, GL/Vulkan allocation scan, Chrome trace with job tracks. | Sampling profiler for one thread (`RAC2_SAMPLE_*`), and a stall dump (`RAC2_STALL_DUMP`, Linux: stacks via signal, wait marks, Vulkan submits). |
| Shared by both | CSV, trace, dump, `request` / `pinned` / `frozen`, thread CPU %, RSS, DRM and Vulkan memory (`Resources`), history, `Summary` (fps, p99, low 1 %). | (same) |

The common core is already most of the code. What differs is where a stage runs, how zones close, and who measures the GPU.

## 2. The model

- **Lane.** A host thread that has stages. The game's `profiler_zones.def` gains `RAC_PROF_LANE(id, name)`. If a game lists
  no lanes, it gets one implicit lane, `kLaneMain`: the model rac1 and rac3 use today.
- **Stage → lane.** `RAC_PROF_STAGE` keeps its arity, so the existing zones.def files stay valid. A new optional line,
  `RAC_PROF_STAGE_LANE(stage, lane)`, places a stage on a lane. An unplaced stage is on `kLaneMain`, except where the game
  thread records it: today's game-thread stages keep their current meaning, "added to the frame".
- **Zones.** Every thread gets its own stack (`thread_local`), registered once with `thread_name` / `lane_attach(lane)`.
  - Both forms close a zone: `end(z)` with a token (unchanged), and `end()` with no token, which closes the top of the
    calling thread's stack.
  - `Phases` is added as rac2 has it.
  - `game_thread_attach()` becomes `lane_attach(kLaneGame)` with the old semantics (a compatibility inline).
- **Frame record.** `FrameRec` keeps its fields. It adds `busy[kLaneCount]` and `waits[kLaneCount]` only when the game has
  more than one lane (`RAC_PROF_LANES > 1`), so rac1's and rac3's records, CSV columns and dump lines do not change.
- **GPU.** Two sources feed one record:
  - the engine's queries around stages (today's path, through `GpuApi`);
  - **pushed** GPU lanes: `RAC_PROF_GPU_LANE(id, name)` plus `gpu_time(g, begin, end, submit)`, as rac2 has it.
  `FrameRec` gains `gpu_lane[kGpuLaneCount]` and `gpu_lane_n[]` (only when a game lists GPU lanes). `gpu_busy` remains the
  queries' figure for a game that uses queries; a game with only pushed lanes gets `gpu_busy` as the sum of its lanes.
- **Game frames.** `vsync_mark()` and `frame_steps(n)` both write `FrameRec::steps`. `vsync_mark` counts into the frame in
  progress from any thread; `frame_steps` sets the count. A game uses one or the other.
- **Bottleneck.** `Bound` stays. When `RAC_PROF_LANES > 1`, the summary also names the busiest lane: `Summary::lane_bound`
  plus a line in the dump. rac2's text is that line.
- **Off path.** Unchanged: one relaxed atomic load per zone when off. When on, the lane stack is `thread_local` (rac2 pays
  this today; rac1 and rac3 pay it in place of their two fixed stacks).

## 3. What stays outside the core

- **Sampler** (`rac/profiler/sampler.{h,cpp}`): rac2's sampling profiler made generic. The thread is chosen by its
  `thread_name`, and it is controlled by `<PREFIX>SAMPLE_PROF` / `SAMPLE_THREAD` / `SAMPLE_FROM`. It is compiled per
  platform (Linux first) and runs only when its variable is set.
- **Stall dump** (`rac/profiler/stall.{h,cpp}`, namespace `rac::stall`): rac2's as it is, Linux only, `<PREFIX>STALL_DUMP`.
  Its wait marks are a contract the game's threads use. `rac::vk` can call `stall::submit` in place of rac2's renderer.
  Its home could be a future diagnostics module instead of `profiler`; it stays here until that module exists.
- **GL allocation scan, counters, parts, FRAME_ACCOUNT**: unchanged. They remain options of `zones.def`.

## 4. Proof: a replay of events

The profiler's numbers depend only on the order and times of its events: zone begin/end, frame marks, GPU results and
samples. The proof replays recorded events against the old code and the new code and compares their outputs.

- **A clock seam.** `detail::now_ms()` becomes the profiler's single clock, with a test setter. Today `steady_clock` is read
  in several places. The seam adds nothing to the off path.
- **The recorder.** A test-only switch (`<PREFIX>PROFILER_RECORD=<file>`) writes each event with its thread, lane and time.
  A game runs its gate's tour once with the old profiler and records it.
- **The replayer.** `tests/profiler_replay`: a program built twice, once against the old `rac::prof` (a `git archive` of
  engine-1.0) and once against the new. Each build feeds the same events on the same threads with the clock seam set, then
  writes `dump`, `export_csv` and the trace.
- **Equal means** byte-equal text for rac1's and rac3's zones.def and options. It is checked with each game's own zones.def
  and with a synthetic one that turns on every option.
- **rac2** is checked the same way against its own `rac2::prof`, through a replayer built on rac2's tree (read-only) with
  rac2's zones written as a zones.def. Its dump is then expected to match except for the header line, which names the
  engine.
- The objects are not byte-identical here, as they were in A4 and A5: the profiler's code changes. What stays identical is
  every output. The games' gates also see the same profiler figures on their tours.

## 5. Steps

| Step | What | Games | Proof |
|---|---|---|---|
| L1 | The clock seam, the recorder, the replayer. A stack per thread, `end()` without a token, `Phases`; `game_thread_attach` kept as a compatibility inline. | rac1, rac3 unchanged | replay: byte-equal dump, CSV and trace |
| L2 | `RAC_PROF_LANE`, `RAC_PROF_STAGE_LANE`, per-lane busy and waits, `lane_bound`, a trace track per lane | rac1, rac3 unchanged (one lane) | replay as L1; a synthetic six-lane zones.def against rac2's numbers |
| L3 | Pushed GPU lanes (`RAC_PROF_GPU_LANE`, `gpu_time`, `gpu_unavailable`), `vsync_mark` / `vsyncs`, `set_gpu_info` beside `GpuApi` | rac1, rac3 unchanged | replay; rac2's recorded GPU events against its own dump |
| L4 | rac2's `profiler_zones.def`; rac2 drops src/profiler/host_profiler.* and forwards `rac2::prof` to `rac::prof`. The Profiler tab reads the same structs. | rac2 switches (its gate) | rac2's replay, then its tour: the same Profiler tab and `RAC2_PROFILER_DUMP` |
| L5 | Sampler and stall dump into the engine; rac2 drops its own | rac2 | rac2's `RAC2_STALL_TEST` and a sampled run |

Deadlocked follows L4 with its own zones.def. Its threads are close to rac2's (SDL3, Vulkan/Metal), so it is expected to
need no new mechanism.

## 6. Questions for the games (before L2)

1. rac3: are the game thread's stages still "added to the frame" once it can also be a lane of its own? The default keeps
   the current meaning; a game opts into lanes by listing them.
2. rac2: is `kLaneMain`'s `kFrameWait` / `kFrameCap` the counterpart of rac1/rac3's `kPacing` (the engine's ids)? If so,
   rac2's zones.def maps them, and the engine's own code (the pacing in `rac::platform`) times them the same way.
3. The trace's track numbers: rac1 and rac3 use fixed numbers (2 + worker + lane; 9 for frames). Lanes get tracks from 20
   on, so existing traces keep their layout.

### Answers so far (2026-12-10)

- **Q2 (rac2).** Only `kFrameCap` is `kPacing`. It is the window thread's wait for the next picture or the frame-rate cap,
  like rac1's `pacer.wait`. `kFrameWait` is the frame slot's fence wait plus the swapchain acquire. It becomes `kAcquire`
  (`RAC_PROF_ACQUIRE 1`) plus a game stage for the fence wait, or stays rac2's own.
  - rac2 also times the game thread's 1/59.94 s wait, `kGamePacing`, as rac1 does under `kPacing`. With lanes, that is
    pacing on two lanes.
  - The engine's id `kPacing` stays the main lane's, the one `rac::platform`'s pacer times.
  - The game lane's pacing is a game stage (rac2's `kGamePacing`). It is marked `wait` so it counts in that lane's waits.
  - For rac1, whose game-thread pacing is `kPacing` today, the split is a choice made at L2, without changing its numbers:
    while rac1 has one lane, both remain `kPacing`.
- **Q3 (rac2).** No impact today. If rac2 adopts the engine's profiler, its lanes take tracks from 20 on.
- **Q1 (rac3).** To be asked after its gate.

## Status

- **L1** (branch `profiler-l1`): `end()` without a token and `Phases` (main and game thread; `RAC_PROF_LANES_STEP 1`), and
  the replay, `tests/profiler_replay/run.sh <engine A> <engine B> <zones.def> <prefix>`.
  - The replay needs no clock seam in the profiler. `fake_clock.h`, force-included, turns `steady_clock` into the
    replay's counter, and the replay defines the `rac::platform` functions the profiler calls (thread CPU, ids, the
    process's resources). The old code therefore replays as it is.
  - Events: the main thread's and the game thread's nested zones, the workers' jobs and parts, counters, `frame_hold` /
    `frame_picture`, and the GPU through a `GpuApi` of the replay's. Each thread runs one step at a time, so a run is
    deterministic: two runs give the same bytes.
  - On an engine with step 1, every other run of zones goes through `end()` and `Phases`. It must give what the token's
    forms give on engine-1.0.
  - Result: rac3's and rac1's zones.def give the same dump, CSV and trace, byte for byte. A one-character change to the
    self-time code is caught by the replay (dump and CSV differ).
  - Not covered: the OpenGL path (`RAC_KNOB_PROFILER_GL 1`). Recording a game's real tour is also still to do: the replay's
    events come from a fixed generator.
- **L2** (branch `profiler-l2`, on `profiler-l1`): the lanes, behind the game's option `RAC_PROF_LANES 1`.
  - `RAC_PROF_LANE(id, name)` and `RAC_PROF_STAGE_LANE(stage, lane)` in zones.def; `lane_attach(lane)` on the lane's thread.
  - A lane's thread has a stack of its own. Its zones' self times add to their stages in whatever frame they end in (a
    zone open across a `frame_mark` is never cut). The token's form, `end()` and `Phases` all work there, and `Zone` /
    `Phases` close a lane's zone even across a `frame_mark`.
  - Each frame then gets every lane's work and waits (`FrameRec::lane_busy` / `lane_wait`, from each stage's lane and its
    `wait` flag). The summary gets the busiest lane, the CSV gets `lane busy:` / `lane wait:` columns, the dump gets a line
    per lane, and a trace gets a track per lane (20 + lane).
  - A stage's lane is the stage's, whichever thread opens it, as in rac2.
  - The replay: rac3's and rac1's zones.def give the same bytes as engine-1.0 (`RAC_PROF_LANES` off, nothing compiled).
    `tests/profiler_replay/lanes` (five lanes after rac2's threads) runs with `run.sh - <engine>`. Each lane's thread runs
    nested zones in all three forms, and the sound's lane leaves one zone open across the frame mark. The replay checks
    every frame's lane times against its own account: 2,995 frame-lanes, none differ. Two runs give the same bytes.
  - Still to do for rac2 (L3): comparing against rac2's own profiler needs its GPU lanes and vsyncs.
- **L3** (branch `profiler-l3`, on `profiler-l2`): the GPU's lanes and the vsyncs.
  - `RAC_PROF_GPU_LANES 1` with `RAC_PROF_GPU_LANE(id, name)`, plus `gpu_time(g, begin, end, submit)` (any thread, counted
    in the frame it is read back in, as in rac2) and `gpu_unavailable(why)`. Each frame gets each lane's time and its
    command buffers, and with no `GpuApi` its GPU busy time is the sum of its lanes.
  - The CSV gets `gpu lane:` columns and the dump a line per lane plus the note. A trace gets tracks 30 + g, calibrated as
    rac2 does (the largest submit - begin).
  - Without a GPU query side, the CSV row is written at the frame's end. Before, a game with neither OpenGL nor a
    `GpuApi` got no CSV rows; no game was in that case.
  - `vsync_mark()` / `vsyncs_total()` are always there: `FrameRec::steps` is `frame_steps` plus the frame's vsyncs, and a
    trace gets the vsyncs' track (29) once there was one. Nothing changes for a game that never calls them.
  - The replay: rac3's and rac1's zones.def give engine-1.0's bytes. The lanes' replay also pushes command buffers from
    the drawing's lane and vsyncs from the game's lane, and checks each frame's GPU lanes, counts and steps: 4,792 checks,
    none differ.
  - Left for L4, with rac2's renderer: `set_gpu_info` (rac2's `Resources` fields for Metal and the Vulkan budget, which
    the engine's struct lacks; changing that struct changes every game's units that read it, so it waits for rac2's
    switch), and the dump's GPU wording for pushed lanes ("frames read back").
- **L4's proof, ready before rac2 switches** (on `profiler-l3`): `tests/profiler_replay/rac2/`.
  - `rac_game/profiler_zones.def` is a draft of rac2's zones.def: its 20 stages in its order (kFrameCap as `kPacing`), its
    lanes and GPU lanes, `kGameThreadWait` and `kProfiler` after them, and `RAC_PROF_LANE_PIPELINE` for the four lanes
    rac2's bottleneck looks at.
  - `run.sh <engine> <rac2 tree>` builds rac2's own `src/profiler/host_profiler.cpp` (read only, 6e2013c) and the
    engine's into one program. The same events go to both on the same threads: every lane's nested zones, vsyncs and
    pushed command buffers.
  - It compares each frame's period, stage times, GPU lanes, command buffers and vsyncs, then the summaries (fps, p99,
    1 % low, each lane's work and waits, the GPU lanes, the busiest). Result: 15,585 checks, none differ.
  - What it took in the engine: a lane's self time and a GPU lane's time are cut to whole nanoseconds / microseconds as
    rac2 cuts them, and the busiest lane follows rac2's rule (`RAC_PROF_LANE_PIPELINE`, then the GPU,
    `Summary::lane_bound == kLaneCount`).
  - Not compared: rac2's text (its dump and `bound_text`, which speak of vsyncs a second), `name_gs_lane`, `set_gpu_info`
    and the sampler / stall dump (L5). Those are rac2's switch, at its gate.
- **Byte identity with the options off** (2026-12-10): everything new, including `end()`, `zone_end_top` and the vsyncs
  (now `RAC_PROF_VSYNC`), is behind the game's options.
  - With rac3's own flags (its build's `rac_profiler` flags.make, OpenGL on) and rac1's (`ninja -t commands`),
    `host_profiler.cpp` compiles to the same object as engine-1.0's (strip --strip-debug, cmp, nm).
  - So do every rac3 unit that includes `host_profiler.h` (11 of 11, against its pinned engine with only the profiler
    swapped) and a sample of rac1's (2).
  - Fixes for rac2's real run, under the options:
    - A lane's thread never reads `g_zone_gen` (the main thread's).
    - The lanes', GPU lanes' and vsyncs' trace events are only the traced frames', as rac2's.
- **Expected at rac2's gate (L4):** the engine's `frame_mark` times its own work (reading back, sampling, the dump) as
  the main lane's stage `kProfiler`; rac2's never did. On a real tour the main lane's work is therefore higher by the
  profiler's own time. In the replay the clock does not move inside `frame_mark`, so it is 0 there. The busiest lane is
  not affected, because rac2's rule leaves the main lane out.
- **L5, the tools** (branch `profiler-l5`, 2026-12-10): rac2's sampler and stall dump are in the engine
  (`rac/profiler/sample_prof.{h,cpp}`, `rac/profiler/stall_dump.{h,cpp}`, namespace `rac::stall`), from rac2-native-game
  6e2013c with `rac2::` -> `rac::` and `RAC2_` -> the game's prefix (`RAC_ENV`).
  - Opt-in: `RAC_KNOB_PROFILER_TOOLS 1` compiles them and has `thread_name` start the sampler. The sampler needs
    `RAC_PROF_VSYNC 1`.
  - Unset (rac1, rac3): no new unit, and `host_profiler.cpp` is still engine-1.0's object with both games' flags.
  - `tests/profiler_replay/tools/run.sh <engine>`: the sampler writes its samples, and the stall dump fires, names the
    stopped thread's wait and ends the process with 86.
  - rac2 at its gate: knob 1, then `rac2::stall` -> `rac::stall` and its `profiler/sample_prof.h` include -> the engine's.
- **What rac2's switch still needed** (on `profiler-l5`, 2026-12-10), each behind a game option that is 0 when unset:
  - `RAC_PROF_GPU_INFO 1` (needs `RAC_PROF_GPU_LANES`). It adds `set_gpu_info(GpuInfoFn, user)`, rac2's callback, called
    on the sampling thread after the `GpuApi`'s. It also adds rac2's `Resources` fields: `gpu_name`, `gpu_driver`,
    `mtl_mem`, `mtl_allocated`, `mtl_working_set`, and `gpu_note` (a copy of `gpu_unavailable`'s note). The dump's GPU
    line names the renderer's device and Metal's memory.
  - `RAC_PROF_RENAME 1` adds `rename_lane(Lane, name)` and `rename_stage(Stage, name)`, called before the threads
    start. rac2's `name_gs_lane(lane, stage)` is `rename_lane(kLaneGs, lane)` + `rename_stage(kGsReplica, stage)`.
  - Not added: `Summary::vsyncs` / `vsync_rate`. rac2 reads them from the steps.
  - `tests/profiler_replay/rac2` sets both options and also checks these calls against rac2's own: 15,588 checks, none
    differ. It builds against rac2's polish tree and against native/1.0, where `rac2::platform` is the engine's (run.sh
    sees the alias).
  - rac1's and rac3's `rac_profiler`, `rac_jobs`, `rac_vk` objects (tests/build) and their replays (dump, CSV, trace) are
    the same bytes as before.
