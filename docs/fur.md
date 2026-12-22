# Fur

`rac::fur` (`src/rac/fur`, opt-in) draws short fur over a skinned model, keeping the model's own colours and lighting. It is
meant to be barely there: a fringe on the outline and fine strokes along the hair inside it.

## How it is drawn

- **Shells.** The furred triangles are drawn again a few times, each time a little farther out along the hair, keeping only
  the dots where a hair passes (`shells.h`). On the outline the shells are seen from the side and make the fringe, so no
  separate fins are drawn: `shell_count` keeps the shells about a pixel apart and gives none when the hair is under
  0.75 pixels long.
- **Hairs in the bind pose.** The hairs are random points in a small volume texture (`hair_volume`) repeated over the bind
  pose's space, not over the UV map: they stay where they are on the skin in every pose and cross the map's seams.
- **Short hair, few shells.** The triangles are sorted by their longest hair into `kLengthClasses` classes, each drawn with
  the shells its own hair needs. A face's short hair would else pay for the ears' tufts: on RAC1's hero, close up at
  5120x1440 on a Radeon 890M, this and the volume took the head's fur from 7.3 ms to about 1.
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
2. Lists the triangles with some hair a second time, by `length_class`, and makes the hairs' texture from `hair_volume`. A renderer without 3D
   textures gives it as a 2D array and defines `FUR_ARRAY` before the fragment GLSL: the slices are mixed there.
3. Builds a variant of its model shader with `kVertexGlsl` and `kFragmentGlsl`: the vertex moves by `fur_offset`; the
   fragment is dropped where `fur_coverage` is about zero, before the lighting, and shaded by `fur_tint`.
4. After all the model's opaque parts, draws the second list blended, with the depth written: each class `shell_count` times,
   all the classes' shells together in the order of their height. Not part by part, nor class by class: the see-through edge
   of a higher shell would hide a lower one of its neighbour's at the seam.

With the fur off a game builds and draws none of this.

Test: `tests/fur`.
