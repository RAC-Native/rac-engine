// The frame's light (rac/scene/light.h's LightData), for the LIT shaders
layout(std430, binding = 10) readonly buffer Light {
    vec4 eye;         // w: -
    vec4 sun;         // to the sun; w: its weight
    vec4 key;         // to the light the level's colours were made with; w: what it takes from the faces turned away
    vec4 key_colour;  // w: the shadows' strength
} light;
