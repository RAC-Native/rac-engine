# Lights per pixel on the models

`src/rac/scene/shaders/model_light.glsl`: the light of a model on one normal, for a fragment shader. First used by RAC1
(Options > Graphics > Per-Pixel Lighting, off by default); step G5 of the graphics plan takes it into the engine's own scene.

## Why

The PS2 games light a model on its vertices: three directional lights and an ambient (the moby's light record) on the
vertex's normal, and the GS interpolates the *colour*. On a mesh of few triangles the light then turns at the edges and
is straight between them, so the triangles show. Interpolating the *normal* and lighting each pixel makes it turn
smoothly. The lights, their colours and the formula stay the game's: the look keeps its style, and at a vertex the
result is the vertex's colour exactly.

The outline does not change: this is shading, not geometry.

## What it has

| Name | What it is |
|---|---|
| `ModelLight` | the lights' directions (a matrix whose rows they are), their colours (a light to a column), each light's share on the faces turned away (`wrap`), the ambient |
| `model_light(l, n, lit, unkeyed)` | the colour on the normal `n`, and the same without the first light (the key: what a shadow hides) |
| `model_normal(between, face)` | the interpolated normal made a unit, on the seen side of the face; the face's own where the normals cancel out or there is none |

Plain GLSL with no buffer, input or extension of its own: a pass includes it, or a game's renderer splices its text into
its shaders (RAC1 does, for OpenGL and Vulkan both).

## Using it

- `n` goes to `model_light` as it comes from the game's normals: turned to the eye (`model_normal`) only for the lights that are
  the host's own (point lights, reflections), as the game's formula lights the back of a face by `wrap` itself.
- A colour the game has already lit (a level's: painted base + lights) is not lit again. To move one light of it, take the
  term off with the normal interpolated **the way the colour is** (`noperspective` where the colour is), not made a unit:
  it is then exactly what the interpolated colour holds. Put the light back with that normal made a unit, not turned to the
  eye: a leaf lit on one side is lit on both in the games, and turned it goes dark seen from behind (RAC1's Kerwan).
- Weights that blend two levels of detail blend the normals too; they must sum to 1.
- A mesh without normals gives 0: `model_normal` falls back to the face.

## Test

`tests/scene/run_model_light.sh` compiles the file as C++ with glm (`GLM_INCLUDE`: where it is) and compares it with the
vertex formula.
