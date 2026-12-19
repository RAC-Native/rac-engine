#version 450
// What a thing mirrors (scene::ShineRange), to be added over what is drawn of it: its picture, as much as the thing's own alpha says
layout(binding = 8) uniform sampler2DArray tex;
layout(binding = 9) uniform sampler2D mirrored;
layout(push_constant) uniform Push {
    mat4 clip;
    vec4 fog;
    vec4 fog_colour;
    vec4 bands;  // w: how much evenly; under 0: by the alpha
};
layout(location = 0) in vec3 uvl;
layout(location = 1) noperspective in vec4 colour;
layout(location = 2) noperspective in float clear_;
layout(location = 4) in vec2 picture;
layout(location = 5) flat in vec3 tint;
layout(location = 0) out vec4 pixel;
void main() {
    float much = bands.w < 0.0 ? texture(tex, uvl).a * colour.a : bands.w;
    // (the fog is taken to be over this too, before it is added, as the GS does with it on: not checked against the game)
    pixel = vec4(mix(fog_colour.rgb, min(texture(mirrored, picture).rgb * tint, 1.0), clear_) * much, 0.0);
}
