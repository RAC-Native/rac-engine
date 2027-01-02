# Pictures between simulation steps

Add `motion` to `RAC_GAME_MODULES` and link `rac::motion`. Supply the game's `glm_headers` target. This is host-side prediction for an already prepared draw list. The game still owns capture, display deadlines, device slots, submission and presentation. Skip capture and carry at 60 pictures per second unless running the diagnostic.

## Scheduling

Use `picture_rate` with the cap, monitor rate and V-Sync. Feed the previous step's missed-deadline flag to `Controller::choose`, then pass its spacing and the requested rate to `Cadence::step` once per simulation step. A step lasts **hz** integer ticks and a full-rate picture lasts **60**. Draw at `plan.fraction(j)` from the same original every time. Even the first picture may need motion. The next step's first slot is at `hz + plan.next_first()` ticks. The host can skip work to protect that deadline. Feed measured durations to `Cost`, aging unused samples once per step.

## Capture and draw

1. Note the world-to-view matrix with `Camera::note` and a simulation step number. Replace repeated captures of the same step. Supply limits in world units and degrees per step, including the relative cut thresholds. On success, invert the world transform returned by `carry` for drawing. Hold the original picture on refusal. For a known next camera record, `recorded` uses that interval or holds an unknown endpoint.
2. Start a private pose set with `Poses::reset`. For each animated object, provide the 64-byte animation job, joint count, numeric clock and optional adjacent key descriptor. The reader returns a contiguous validated range or null. Only capture calls it. The job and descriptors follow `rac/anim/pose.h`. The two-argument live solver and the snapshot use the same arithmetic. Jobs requiring the separate work buffer or a precomputed bind pose need their own adapter. Sample in EE float mode on a single drawing thread. A refused sample leaves the original joints untouched.
3. Derive draw entries from `Body`. Give each a nonzero per-frame id, a stable lifetime key, world transform, clock identity, pose index and valid joint range. The joint type has four rows `r[0..3]` with x, y and z, translation last. Every entry noted needs its key, also one with no pose: two entries with the same key are taken for one body. Fill known owner ids and tips before `Objects::note`. That call can infer links, and saves the original joints. Invalidate the history across unrelated scenes.
4. For each picture, start from those joints and call `Objects::carry` with a recorded displacement lookup (null if none) and a pose sampler. Left-multiply each part by the returned delta for its id. Missing entries retain their original transforms. Restore the original buffers before changing views. Keep capture and sampling of a history serialized.

## Checking a port

Call `Check::measure` with the actual step and its camera in world space before `predict` with a whole-step sample. Supply a class id per entry and the origin of each joint in bind space. Record optional fractional draws with `picture`. Use stable reason strings. Call `report` at the end of a finite run. Compare the coverage, error and fraction tables across builds with identical input, including holds. The tests under `tests/motion` use synthetic data.
