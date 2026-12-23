# A crate shared by three games

This is one part of [stage D](DESIGN.md#7-staged-migration) on the way to [N6](native-engine.md).
A level already supplies the objects and chooses their updates. Keep both of those decisions.
Share the code that acts on an object. For example, putting a group of crates on the floor
also makes links between neighbours and passes a moving platform up the stack. The order
of those writes and even the last walk that discards its distances are observable.

## Where the boundary goes

Use an opt-in, header-only `logic` module in `src/rac/logic/` for behaviours and their services.
Put the reusable view beside the existing list code in `src/rac/moby/view.h`. Neither needs
to own the objects. Leave `src/rac/engine/` for the eventual pool, registry and engine integration.
A future `MobyPool` can supply views of its own records, and a `ClassRegistry` can point at the
same const behaviours that today's update tables reach through an adapter. No shadow pool,
second class registry, per-object allocation or saved host pointer is needed now.

**Should new layouts join the named layouts in `moby/layout.h` or live in each game?**
I recommend each game's `src/game/ovl/`. Derive the description from its existing layout,
reuse the fields already there and put new constants next to the code that confirms them.
One description is bound when compiling a game. The engine names the operations it needs.
The game supplies its level translation, field locations, policies and any calls still made
to local code. A test can supply those same operations on synthetic data.

For example, the common view and one possible description have these declarations
(in the game's PS2 namespace, with the view in `moby`).

```cpp
template<class G> class Moby {
    uint32_t ea_;
public:
    explicit Moby(uint32_t ea) : ea_(ea) {}
    uint32_t address() const { return ea_; }
    auto state() const { return G::state.at(ea_); }
    auto pose_count() const { return G::pose_count(ea_); }
    template<class Vars> Vars vars() const { return Vars(G::vars.at(ea_)); }
};

struct Game : ExistingLayout {
    static constexpr Field<uint8_t> state{0x20};
    static constexpr Field<uint32_t> vars{0x68};
    static uint16_t pose_count(uint32_t m);
    static uint32_t at(uint32_t reference);
    struct Calls;
};
```

A field returns a typed reference with reads and assignments through `ee_read` and `ee_write`.
The view is an address. Never cast RAM to a record. Give each offset a source and assert
record sizes and offsets at compile time. Keep unknown fields named by offset. In particular
the example's pointer moves to +0x78 in RAC1, and its pose count must go through
`moby_pose_count` even when the pose key has moved out of RAM. Use `OV()`, `image_table()`
and `LV()` behind `at` for reference addresses. Object pointers are already live addresses.

## A service and a behaviour

```cpp
template<class G> struct Crate {
    class Vars;
    static void crate_settle(moby::Moby<G> m, typename G::Calls& calls);
};

template<class G> struct CrateBehaviour {
    using Object = moby::Moby<G>;
    using Calls = typename G::Calls;
    virtual void update(Object m, Calls& calls) const = 0;
protected:
    static void validate_links(Object m, Calls& calls);
    static void settle_if_needed(Object m, Calls& calls);
};

struct GameCrate final : CrateBehaviour<Game> {
    void update(Object m, Calls& calls) const override;
};
```

Register one immutable instance. Pass any calling context on the stack, including the
bridge to translated helpers. Use one virtual entry per object. Helpers, group walks,
maths and fields bind statically. Overloads distinguish argument types. A hook in
`Calls` can reach the game's own ray test, path storage, retirement, shatter or drops.

I would split the update earlier than the sketch in the brief. Overriding just the break
step loses which frame receives the first hit. Share the steps in the base and let each
override order them. RAC1 validates links every frame, handles a possible hidden start
and sets bits 0x14 **after** settling. RAC2 checks the stack and takes hits before the
state switch. RAC3 can retire class 506 immediately. Its separate initializer runs
**before** the active check and the new state can run in that very frame. In the last
two games the bits are set before settling, and a word in the variables can inhibit it.

Inside settlement use one algorithm. Start a lone crate or walk the group, link on a
downward hit, visit stacks from their bases, then walk pairs. Preserve the exact quarter
turn (one bit different in RAC2), the extra slot class 512 in the later tests, and the
RAC1-only propagation of the word at +0xcc. The later variables start this group of
fields at +0xa0 or +0xd0. Keep the two forms of retirement behind a hook.

**Open discrepancy in RAC1.** For class 501 both paths in the disc routine index a
table at `0x14ee90`. The current native `crate_settle_start` uses `0x15ee90`. A slot with
different values there can change whether the crate is retired. Treat the slot base as
part of the description. Changing it would be a gameplay fix and needs a separate decision.

## Choosing what to share

| Entry (NTSC-U) | RAC1 L0 | RAC2 L1 | RAC3 L1 | Boundary |
|---|---|---|---|---|
| `crate_update` | 2cf218 | 391080 | 33a5c0 | Behaviour and ordered steps |
| Initialization within the update | inline | inline | 33ae40 | Local ordering |
| `crate_settle` | 2cfcb8 | 3918d0 | 33b0d0 | Shared service |
| `crate_stack_update` | 2d1428 | 3927e8 | 33c4d0 | Existing calls at this boundary |
| `crate_break_drops` | 2d0538 | 392158 ? | 33b940 ? | Game hook |
| `crate_shatter` | 2d09b8 | 3922b0 ? | 33be30 ? | Game hook |

Question marks mean a proposed name. The stack motion is a separate decision from
settling. The first two share much of their falling and riding code. The third also
checks motion independently of the stack flags and changes the ground and hero tests.
Do not grow the first example into a port of everything reachable from an update.

Use one implementation for different offsets, constants and tables. Name up to three
small policies by their effect, including any original bug. Isolate a differing step
behind a hook or override. At a fourth rule or roughly a quarter of the control flow
changing, keep separate routines composed from smaller services. Two games can share
without the third. Compare callers and data before using a similarity score.

## Binding and proof

| Game | Classes using this update across the levels | Entry |
|---|---|---|
| RAC1 | 500, 501, 502, 505, 511 | Keep `ovl_register_moby_fn` and the existing oracle entry points. |
| RAC2 | 500, 501, 505, 511, 512 | Register the port by image and address. Keep `rc::generated` for the original. |
| RAC3 | 500, 501–506, 511 | Register after the translations with the same address, overlay and exchange mask. Retain the original for the check hook. |

RAC2 installs the override when selecting an image. RAC3 replaces an entry at the same
key. A pointer call in RAC3 goes straight to the registered function, so installing a
hook alone misses it. Pass the original to the checker from the adapter. The extra entry
at +0x150 in 33 overlays is inside a switch. Counting up to the next entry splits the
body, even though all 34 registrations refer to the same folded update. The direct calls
to settlement are inside the update or its initialization. Replace that path at the
class entry, with no change to generation.

For each service, run the EE original and the native code from the same synthetic
records and inputs in `tests/logic`. Check all writable memory after each call, helper
arguments and order, both edges of branches, and a deliberately wrong result. Keep
disc images local. Run batch 65, `RAC2_ORACLE` and `RAC3_PORT_CHECK` (sink thread off)
on at least three levels each. Count comparisons by level. A missing call proves nothing.
Compare complete behaviour traces against clean builds and RAM hashes in the first
and third games. Investigate every difference, including unused stack bytes, and
record evidence of unread scratch before allowing any exception.
