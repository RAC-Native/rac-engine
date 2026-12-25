// (tests/look/run.sh) the GLSL bodies of the sun's shadows and rays as files: look_bodies <directory>
#include <rac/look/glsl.h>
#include <rac/look/shadow_glsl.h>

#include <cstdio>
#include <string>

int main(int, char** v) {
    namespace g = rac::look::glsl;
    const struct {
        const char *name, *text;
    } all[] = {{"kRaysMaskBody", g::kRaysMaskBody}, {"kSunSeenBody", g::kSunSeenBody}, {"kSunShadeBody", g::kSunShadeBody}, {"kSunCubeBody", g::kSunCubeBody}};
    for (const auto& b : all) {
        std::FILE* f = std::fopen((std::string(v[1]) + "/" + b.name + ".glsl").c_str(), "w");
        if (f == nullptr || std::fputs(b.text, f) < 0 || std::fclose(f) != 0) return 1;
    }
    return 0;
}
