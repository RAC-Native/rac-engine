#version 330 core
// The world's pixels on the Wii U's GX2: rac/scene/shaders/world.frag's (CUTOUT, FRINGE as there; not LIT). The pixels are what this GPU has
// least of: two parameters across the screen (world.vert packs what the fog leaves with the place in the texture), one texture, no branch
uniform sampler2DArray rac_tex_8;
layout(std140) uniform Push {
    mat4 clip;
    vec4 fog;
    vec4 fog_colour;
    vec4 bands;
};
in vec4 uvlc;
noperspective in vec4 colour;
out vec4 pixel;

void main() {
    vec4 c = clamp(texture(rac_tex_8, uvlc.xyz) * colour, 0.0, 1.0);  // (what would be over 1 is only ever drawn as 1; the tests are under it)
#ifdef CUTOUT
    if (c.a < fog_colour.w) discard;
#elif defined(FRINGE)
    if (c.a >= fog_colour.w || c.a <= 0.0) discard;
#endif
    pixel = vec4(mix(fog_colour.rgb, c.rgb, uvlc.w), c.a);
}
