# Player activities in a running world

The interfaces are opt-in. A game with one global camera and no network session
can leave its current update, audio and render paths alone. No engine singleton
stores a room, a player or a pointer into game memory.

## Integrating a game

1. Translate the game's player numbers into zero-based `PlayerId` once at the
   boundary. Use `ViewId` to decide what to draw. A pad slot identifies a
   physical control device on one machine only.
2. Keep a `PlayerActivities<Handle, N>` in the simulation. Start a claim when
   boarding or activation succeeds, before switching away from the actor.
   Resolve the owner before proximity on later updates. Use a stable object ID
   valid across peers. Release on completion, despawn or departure, and clear
   before reusing IDs in a new level. Include claims in join and repair data.
3. Run callbacks that can write gameplay state once on every peer in the
   actor's context. A view may hide their draw packets, but skipping the
   callback based on a local camera can break synchronization. Preserve
   per-view camera, HUD and effects separately from world changes.
4. For a scripted sequence use `PlayerFocus{actor, Audience::everyone}` for
   story events, or `Audience::owner` for personal interactions. Apply script
   movement and other actor effects only to `controls(player)`. Use
   `watches(player)` to route input and `visible(view)` for camera selection.
   Keep the world tick running. A viewer does not acquire the actor's pose.
5. For video, set `SceneClock::frames` from matching game metadata. Sample the
   actor's skip button once per tick. When `advance()` returns false, retire
   the clock and continue the waiting script once. Serialize focus, clock and
   the script continuation. Decode, audio, local frame dropping and seeking
   must never determine the tick of completion.

## Group decisions

`rac/net/consent.h` is independent of travel and UI. In an ordered stream
authenticate each sender, allocate a fresh nonzero serial and freeze the
admitted player mask. The author already agrees. Apply answers to that serial,
then call `advance` once per tick on every peer. Commit only on `unanimous`.
Cancel on member replacement even if the mask will be identical. Include a
pending question in snapshots or prevent transfers until the vote completes.
A local preview of a destination needs no question.

## Local presentation

Keep device preferences in the local profile. Apply `snd989_own_playback`
only to the listening mixer. For private UI, use `rac::ps2::GsSnapshot<Transfer>` from
`rac/ps2/gs_snapshot.h` with a transfer state specific to the GS implementation.
RAC1 wraps this with `LocalMemory::snapshot` and
`LocalMemory::exchange_bytes` at a safe render boundary, pair entry and exit,
and keep the simulation's GS state separate. Leave shared timing and world
rules in the synchronized stream.

Run the net suite in Debug, including `net_activity` and `net_consent`.
Each game still needs integration tests for its own script triggers, removal,
repaired snapshots and the views on both sides of a two-player session.

## Shared triggers

Use `rac::for_each_contact<MaxPlayers>(test, apply)` for a trigger with
independent effects on several players. The read-only test filters absent
players and evaluates the simulation's contacts. Effects run once for each
matching player, in ID order, after the full set has been sampled. Restore
any temporary player context before the shared object resumes. The return
value tells whether anyone matched. Advance shared timers, particle systems
and switches once per object update. Keep exclusive claims for interactions
with a single owner, such as a cockpit.

## Joining an optional activity

Use `rac::Invitation` for a fixed invitation window. The initiator joins
immediately. Capture the eligible mask once, consume synchronized answers
and advance once per tick. Remove disconnected players before reusing a
slot. Missing answers expire without affecting anyone else's selection.
Serialize waiting, joined and remaining with the activity. Keep travel
consent separate as it requires unanimous agreement.

## Returning a player to safe ground

Keep a `rac::RespawnTrail<Pose>` per player and map. Supply a pose without
pointers, an on-foot stability test and a squared distance function. Store
the actor's checkpoint separately from sampled ground. Test each candidate
against current collision, hazards and clearance in the game's adapter.
Serialize only populated poses, count, stable ticks and the optional
checkpoint. Bound counts before installation. Discard history on map change
or departure. The engine does not prescribe a death delay or checkpoint
policy. See `tests/net/test_activity.cpp` for settling, spacing, tie breaks,
failed probes and stale invitations.
