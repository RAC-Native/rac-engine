#!/usr/bin/env python3
"""tests/look/glsl_test.py: light_glsl.h, material_glsl.h and water_glsl.h compile, whole and with each hook, for OpenGL and Vulkan, as a game's
fragment shader splices them (glslangValidator; without it: skipped, exit 77)."""
import itertools
import pathlib
import shutil
import subprocess
import sys
import tempfile

ENGINE = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE / "src" / "rac" / "look"))
import look_glsl  # noqa: E402

HEAD = """#version 460
const int uShOn = 1, uShPass = 0, uShDebug = 0, uPtN = 4, uPtGame = 1;
layout(std140, set = 0, binding = 0) uniform U {
    vec4 uPtPos[96]; vec4 uPtCol[96]; mat4 uPtVP; vec4 uShKey; vec4 uSsrSky; vec3 uShSun; float uShSunK; vec3 uShCam; float uShStrength;
    mat4 uSsrVP; vec4 uSsrZ; float uPtNear; vec4 uPtAim[96]; vec4 uPtDown[24]; };
layout(set = 0, binding = 1) uniform samplerCubeArrayShadow uPtMap;
layout(set = 0, binding = 2) uniform usampler2D uPtTiles;
layout(set = 0, binding = 3) uniform sampler2D uSsrCol;
layout(set = 0, binding = 4) uniform sampler2D uSsrDepth;
layout(std430, set = 0, binding = 12) readonly buffer RacMatTable { vec4 uEmis[256]; vec4 uMat[256]; vec4 uMat2[256]; };
#ifdef RAC_LOOK_WAVES
layout(set = 0, binding = 5) uniform sampler2D uWvMap;
#define uWvBox uMat2[250]
#define uWvLook uMat2[249]
#endif
layout(location = 0) in vec3 vShWorld;
layout(location = 1) in vec3 vShNormal;
layout(location = 2) noperspective in vec3 vShNormalG;
layout(location = 3) flat in uint vSlot;
layout(location = 4) in vec3 vCol;
layout(location = 0) out vec4 Frag;
float sh_vis = 1.0;
vec4 sh_ptv = vec4(1.0), sh_state = vec4(1.0);
vec3 sh_n = vec3(0.0, 0.0, 1.0), sh_ng = sh_n, sh_nk = sh_n;
"""
MATERIAL = ("kMatCommon", "kMatSky", "kMatLight", "kMatPicture", "kMatWaterSky", "kMatShimmer", "kMatRelief", "kMatGrass", "kMatWaves", "kMatSurface")
MAIN = """
void main() {
    %s
    vec3 c = sh_points(vCol), tex = vec3(0.5) + 0.0 * sh_mat_uv(vCol.xy, vSlot).xyx;
    %s
    vec4 under = vec4(vCol, 0.5);
    Frag = vec4(sh_material(sh_emissive(c * tex, vCol * tex, tex, vSlot), vCol * tex, tex, c, vSlot), sm_grass(vSlot, 1, 4));
#ifdef RAC_LOOK_WAVES
    wv_over(under.rgb, under.a);
    Frag += under;
#endif
}
"""
HOOKS = ("RAC_LOOK_NO_TILES", "RAC_LOOK_NO_AIM", "RAC_LOOK_BAKED", "RAC_LOOK_NO_SKY", "RAC_LOOK_NO_PICTURE", "RAC_LOOK_WAVES")


def shader(b, moby):
    normal = (ENGINE / "src" / "rac" / "scene" / "shaders" / "model_light.glsl").read_text()
    text = HEAD + normal + b["kLightAim"] + b["kLightPoints"] + b["kLightGlow"] + "".join(b[k] for k in MATERIAL) + b["kLightWorldNormal"]
    return text + (b["kLightPointsMoby"] if moby else "") + MAIN % ("px_world();", "c = sh_points_moby(c);" if moby else "")


def main():
    glslang = shutil.which("glslangValidator") or shutil.which("glslang")
    if glslang is None:
        print("no glslangValidator: skipped")
        return 77
    b = look_glsl.bodies(ENGINE / "src")
    hooks = [()] + [(h,) for h in HOOKS] + [HOOKS]
    failed = n = 0
    with tempfile.TemporaryDirectory() as tmp:
        f = pathlib.Path(tmp) / "t.frag"
        for vulkan, moby, on in itertools.product((False, True), (False, True), hooks):
            defs = [*on, "SH_PIXEL", *(("SH_SPLIT", "SH_MOBY") if moby else ("SH_POINTS",))]
            if vulkan:  # (what a generator puts in the descriptor sets: the head's sets, and uMatSky's own)
                text = shader(b, moby)
            else:
                text = shader(b, moby).replace("set = 0, ", "").replace("vec4 uPtAim[96]; vec4", "vec4")
            head, rest = text.split("\n", 1)
            f.write_text(head + "\n" + "".join(f"#define {d}\n" for d in defs) + rest)
            r = subprocess.run([glslang, "-V" if vulkan else "-G", *(["--target-env", "vulkan1.2"] if vulkan else ["--auto-map-locations", "--auto-map-bindings"]),
                                "-S", "frag", "-o", str(pathlib.Path(tmp) / "t.spv"), str(f)], capture_output=True, text=True)
            n += 1
            if r.returncode != 0:
                failed += 1
                print(f"FAILED {'Vulkan' if vulkan else 'OpenGL'} {defs}\n{r.stdout[:1500]}")
    print(f"{n} shaders, {failed} failed")
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
