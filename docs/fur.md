# Fur

`rac::fur` (`src/rac/fur`, opt-in) draws short fur over a skinned model, keeping the model's own colours and lighting. It is
meant to be barely there: a fringe on the outline and fine strokes along the hair inside it.

## How it is drawn

- **Shells.** The furred triangles are drawn again a few times, each time a little farther out along the hair, keeping only
  the dots where a hair passes (`shells.h`). On the outline the shells are seen from the side and make the fringe, so no
  separate fins are drawn: `shell_count` keeps the shells about a pixel apart and gives none when the hair is under
  0.75 pixels long.
- **Hairs in the bind pose.** The hairs are random cells in the bind pose's space, each a line along the normal. They stay
  where they are on the skin in every pose, do not depend on the UV map's scale and cross its seams.
- **Locks.** Noise smeared along the hair gathers the hairs into locks of the same height and brightness: fine strokes on
  the skin, small points on the outline.
- **Colour.** Each hair takes the colour the game's own shader gives that point (texture and light), a little darker at the
  root and lighter at the tip, with a small change from one lock to the next.

## The groom

A groom says where the model has fur, how long it is and which way it lies. It is a text file of a few guides placed by hand
in the bind pose (`groom.h` has the format): each vertex blends the guides near it. Rectangles in UV and boxes limit the fur,
so that eyes, noses, gloves and clothes have none. A groom is our own work: it holds no game data and is not traced from the
game's pictures.

## What a game does

1. Reads a groom and, for each furred class, packs `Groom::at` of every vertex into an attribute of four signed bytes.
2. Lists the triangles with some hair a second time.
3. Builds a variant of its model shader with `kVertexGlsl` and `kFragmentGlsl`: the vertex moves by `fur_offset`; the
   fragment is dropped where `fur_coverage` is about zero, before the lighting, and shaded by `fur_tint`.
4. After all the model's opaque parts, draws the second list `shell_count` times from the skin out, blended, with the depth
   written. Not after each part: the next part's edge would be hidden behind the see-through edge of its neighbour's shells.

With the fur off a game builds and draws none of this.

Test: `tests/fur`.
