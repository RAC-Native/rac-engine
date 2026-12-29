// The frame's light (rac/scene/light.h's LightData), for the LIT shaders
#ifndef RAC_LIGHT_SET
#define RAC_LIGHT_SET
#endif
layout(std430, RAC_LIGHT_SET binding = 10) readonly buffer Light {
    vec4 eye;         // w: how many cascades
    vec4 sun;         // to the sun; w: its weight
    vec4 key;         // to the light the level's colours were made with; w: what it takes from the faces turned away
    vec4 key_colour;  // w: the shadows' strength
    vec4 sky;         // what is mirrored where nothing else is; w: a clock, in seconds
    vec4 texel;       // each cascade's, in the world; w: how many point lights
    vec4 part;        // how much of the map's side each fills
    mat4 to_map[3];   // the world to each cascade, the nearest first
} light;
