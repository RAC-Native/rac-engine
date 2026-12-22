// The light of a model on one normal: its three directional lights and its ambient, with and without the first of them (the
// key light: what a shadow hides). For the pixels, on the interpolated normal: the light turns smoothly across a face, where
// the colour interpolated between the vertices shows the triangles. Plain GLSL, no buffer and no input of its own: an object
// pass's shaders include it, a game's own renderer splices the text into its shaders (docs/pixel-light.md).
struct ModelLight {
    mat3 to_light;  // to_light * n: the three lights' cosines (a light to a row)
    mat3 colour;    // a light to a column
    vec3 wrap;      // what each light gives the faces turned away, a share of its cosine
    vec3 ambient;
};

void model_light(ModelLight l, vec3 n, out vec3 lit, out vec3 unkeyed) {
    vec3 d = l.to_light * n;
    d = max(d, -d * l.wrap);
    vec3 rest = l.ambient + l.colour[1] * d.y + l.colour[2] * d.z;
    unkeyed = max(rest, 0.0);
    lit = max(rest + l.colour[0] * d.x, 0.0);
}

// The interpolated normal made a unit again, on the side of the face that is seen (`face`: that face's, toward the eye): for the
// lights that ask which side they are on. `face` where the normals between the vertices cancel out.
vec3 model_normal(vec3 between, vec3 face) {
    float l = dot(between, between);
    if (!(l > 1e-12)) return face;
    between *= inversesqrt(l);
    return dot(between, face) < 0.0 ? -between : between;
}
