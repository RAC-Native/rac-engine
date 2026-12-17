"""tests/skin/test_detail_layers.py: general detail-layer tools on made-up models (no game data):
    python3 -m unittest tests/skin/test_detail_layers.py
"""
from __future__ import annotations

import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

try:
    import numpy as np
    from PIL import Image
    HAS_DEPS = True
except ImportError:
    HAS_DEPS = False

HERE = Path(__file__).resolve().parent
TOOLS_SKIN = HERE.parents[1] / "tools" / "skin"
if str(TOOLS_SKIN) not in sys.path:
    sys.path.insert(0, str(TOOLS_SKIN))

if HAS_DEPS:
    import detail_mask  # noqa: E402
    import detail_materials  # noqa: E402
    import detail_recipe  # noqa: E402


def _model_a_spec() -> dict:
    """Made-up character-style model with two textures, 5 materials, overrides and seam lines."""
    return {
        "name": "Synthetic Actor",
        "game": "skintest",
        "character": "actor",
        "materials": {
            "coat_fur": {"generator": "fur", "params": {"strand_length": 14.0, "opacity": 0.25}},
            "glove_leather": {"generator": "leather", "params": {"grain_size": 5.0, "opacity": 0.24}},
            "clasp_metal": {"generator": "metal", "params": {"scratches": 3, "opacity": 0.25}},
            "soft_pad": {"generator": "pad", "params": {"opacity": 0.12}},
            "smooth_eye": {"generator": "none"},
            "woven_cloth": {"generator": "cloth", "params": {"weave_period": 4.5, "opacity": 0.26}},
        },
        "textures": {
            "0102030405060708": {
                "label": "body",
                "base_size": [64, 64],
                "scale": 2,
                "filter": "bilinear",
                "pad_uv": 0.015,
                "regions": [
                    {"id": 1, "name": "fur", "material": "coat_fur"},
                    {"id": 2, "name": "leather", "material": "glove_leather"},
                    {"id": 3, "name": "metal", "material": "clasp_metal"},
                    {"id": 4, "name": "pad", "material": "soft_pad"},
                    {"id": 5, "name": "eye", "material": "smooth_eye"},
                ],
                "shapes": [
                    {
                        "name": "head",
                        "region": "fur",
                        "params": {"flow_deg": 90.0, "strength": 0.7, "edge_fade_px": 16.0},
                        "polygon": [[0.05, 0.05], [0.45, 0.05], [0.45, 0.45], [0.05, 0.45]],
                    },
                    {
                        "name": "hand",
                        "region": "leather",
                        "params": {"contour_seams": False},
                        "polygon": [[0.52, 0.05], [0.95, 0.05], [0.95, 0.45], [0.52, 0.45]],
                    },
                    {
                        "name": "strap",
                        "region": "leather",
                        "params": {"contour_seams": True, "seam_inset_px": 4.0},
                        "polygon": [[0.05, 0.55], [0.45, 0.55], [0.45, 0.72], [0.05, 0.72]],
                    },
                    {
                        "name": "clasp",
                        "region": "metal",
                        "params": {"flow_deg": 15.0},
                        "polygon": [[0.55, 0.55], [0.75, 0.55], [0.75, 0.75], [0.55, 0.75]],
                    },
                    {
                        "name": "sole_pad",
                        "region": "pad",
                        "polygon": [[0.78, 0.55], [0.95, 0.55], [0.95, 0.75], [0.78, 0.75]],
                    },
                    {
                        "name": "eye_iris",
                        "region": "eye",
                        "polygon": [[0.10, 0.80], [0.28, 0.80], [0.28, 0.94], [0.10, 0.94]],
                    },
                ],
                "seam_lines": [
                    {
                        "region": "leather",
                        "points": [[0.55, 0.25], [0.92, 0.25]],
                        "params": {"dark_opacity": 0.28, "hi_opacity": 0.14},
                    }
                ],
            },
            "1112131415161718": {
                "label": "garment",
                "base_size": [32, 64],
                "scale": 2,
                "regions": [
                    {"id": 1, "name": "cloth", "material": "woven_cloth"},
                ],
                "shapes": [
                    {
                        "name": "panel",
                        "region": "cloth",
                        "polygon": [[0.05, 0.05], [0.95, 0.05], [0.95, 0.95], [0.05, 0.95]],
                    }
                ],
            },
        },
    }


def _model_b_spec(hand_file: str) -> dict:
    """Second, completely different made-up model (prop/box) with wood, rubber, metal and a hand PNG."""
    return {
        "name": "Synthetic Prop",
        "game": "skintest",
        "character": "prop",
        "textures": {
            "a1a2a3a4a5a6a7a8": {
                "label": "box",
                "base_size": [48, 48],
                "scale": 4,
                "pad_uv": 0.01,
                "regions": [
                    {"id": 1, "name": "planks", "material": "wood", "params": {"opacity": 0.30}},
                    {"id": 2, "name": "brackets", "material": "metal", "params": {"scratches": 2}},
                    {"id": 3, "name": "bumper", "material": "rubber", "params": {"tread_period": 10.0}},
                ],
                "shapes": [
                    {
                        "name": "side_planks",
                        "region": "planks",
                        "params": {"flow_deg": 0.0},
                        "polygon": [[0.04, 0.04], [0.96, 0.04], [0.96, 0.60], [0.04, 0.60]],
                    },
                    {
                        "name": "corner_bracket",
                        "region": "brackets",
                        "polygon": [[0.04, 0.65], [0.46, 0.65], [0.46, 0.96], [0.04, 0.96]],
                    },
                    {
                        "name": "rubber_foot",
                        "region": "bumper",
                        "polygon": [[0.54, 0.65], [0.96, 0.65], [0.96, 0.96], [0.54, 0.96]],
                    },
                ],
                "seam_lines": [
                    {
                        "region": "planks",
                        "points": [[0.06, 0.32], [0.94, 0.32]],
                        "params": {"groove_only": True, "dark_opacity": 0.30},
                    }
                ],
                "hand_layers": [
                    {"file": hand_file, "blend": "normal", "opacity": 0.65, "region": "planks", "order": "after"},
                    {"file": hand_file, "blend": "screen", "opacity": 0.2, "order": "before"},
                ],
            }
        },
    }


@unittest.skipUnless(HAS_DEPS, "requires numpy and Pillow")
class DetailLayersTest(unittest.TestCase):
    def test_two_models_determinism_and_masks(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            spec_a = root / "actor.json"
            spec_b = root / "prop.json"
            hand_png = root / "stencil.png"

            # Synthetic 192x192 hand-painted overlay for model B (48x48 * scale 4).
            rgba = np.zeros((192, 192, 4), dtype=np.uint8)
            rgba[20:40, 20:60] = (240, 210, 80, 180)
            Image.fromarray(rgba, mode="RGBA").save(hand_png)

            spec_a.write_text(json.dumps(_model_a_spec(), indent=2), encoding="utf-8")
            spec_b.write_text(json.dumps(_model_b_spec(hand_png.name), indent=2), encoding="utf-8")

            out1 = root / "out1"
            out2 = root / "out2"
            detail_recipe.build_recipes([spec_a, spec_b], out1)
            detail_recipe.build_recipes([spec_a, spec_b], out2)

            files1 = sorted(p.name for p in out1.iterdir())
            files2 = sorted(p.name for p in out2.iterdir())
            self.assertEqual(files1, files2)
            for name in files1:
                self.assertEqual((out1 / name).read_bytes(), (out2 / name).read_bytes(), f"non-deterministic: {name}")

            skin = json.loads((out1 / "skin.json").read_text(encoding="utf-8"))
            self.assertEqual(
                set(skin["textures"].keys()),
                {"0102030405060708", "1112131415161718", "a1a2a3a4a5a6a7a8"},
            )

            # Verify hand layer ordering and mask/layer dimensions on model B.
            box_entry = skin["textures"]["a1a2a3a4a5a6a7a8"]
            self.assertEqual(box_entry["scale"], 4)
            self.assertEqual(box_entry["overlay"][0]["blend"], "screen")
            self.assertNotIn("region", box_entry["overlay"][0])
            self.assertEqual(box_entry["overlay"][-1]["blend"], "normal")
            self.assertEqual(box_entry["overlay"][-1]["region"], 1)

            with Image.open(out1 / box_entry["mask"]) as im:
                self.assertEqual(im.size, (192, 192))
                mask_ids = np.asarray(im.convert("RGBA"))[..., 0]
                self.assertEqual(set(int(v) for v in np.unique(mask_ids)), {0, 1, 2, 3})

            # Verify model A layer region isolation and smooth fur edge feathering.
            body_entry = skin["textures"]["0102030405060708"]
            body_mask = np.asarray(Image.open(out1 / body_entry["mask"]).convert("RGBA"))[..., 0]
            self.assertEqual(body_mask.shape, (128, 128))
            self.assertEqual(set(int(v) for v in np.unique(body_mask)), {0, 1, 2, 3, 4, 5})
            # Region 5 ('eye', generator 'none') must have no procedural layers.
            self.assertFalse(any(l.get("region") == 5 for l in body_entry["overlay"]))
            for layer in body_entry["overlay"]:
                arr = np.asarray(Image.open(out1 / layer["file"]).convert("RGBA"))
                self.assertEqual(arr.shape[:2], (128, 128))
                rid = layer["region"]
                self.assertTrue(np.all(arr[body_mask != rid, 3] == 0), f"leak outside region {rid} in {layer['file']}")
                self.assertTrue(np.any(arr[body_mask == rid, 3] > 0), f"empty inside region {rid} in {layer['file']}")

            # Check fur edge fade: polygon rim pixel has lower alpha than deep interior pixel.
            fur_layer = next(l for l in body_entry["overlay"] if l["region"] == 1)
            fur_alpha = np.asarray(Image.open(out1 / fur_layer["file"]).convert("RGBA"))[..., 3]
            # Head polygon spans [0.05..0.45] -> pixels ~6..58; edge ~6..7 feathers smoothly to interior ~32.
            self.assertEqual(int(fur_alpha[5, 32]), 0)
            self.assertLess(int(fur_alpha[6, 32]), int(fur_alpha[7, 32]))
            self.assertLess(int(fur_alpha[7, 32]), int(fur_alpha[32, 32]))
            self.assertEqual(int(fur_alpha[32, 32]), 255)

            # Check metal has no wireframe white outline at the polygon boundary.
            metal_scratches = [l for l in body_entry["overlay"] if l["region"] == 3 and l["blend"] == "screen"]
            if metal_scratches:
                sc_alpha = np.asarray(Image.open(out1 / metal_scratches[0]["file"]).convert("RGBA"))[..., 3]
                # Clasp polygon edge at row 71 (0.55*128 ~= 70.4) must not be a solid bright border.
                self.assertLess(float(sc_alpha[71, 71:95].mean()), 25.0)

    def test_validation_errors(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)

            def run_spec(spec_obj: dict):
                p = root / "bad.json"
                p.write_text(json.dumps(spec_obj), encoding="utf-8")
                detail_recipe.build_recipes([p], root / "out")

            # Unknown generator name
            bad = _model_a_spec()
            bad["materials"]["coat_fur"]["generator"] = "not_a_material"
            with self.assertRaisesRegex(ValueError, "unknown generator"):
                run_spec(bad)

            # Unknown material referenced by a region
            bad = _model_a_spec()
            bad["textures"]["0102030405060708"]["regions"][0]["material"] = "unobtanium"
            with self.assertRaisesRegex(ValueError, "unknown material"):
                run_spec(bad)

            # Unknown parameter key
            bad = _model_a_spec()
            bad["materials"]["coat_fur"]["params"]["bogus_knob"] = 1.0
            with self.assertRaisesRegex(ValueError, "unknown parameter"):
                run_spec(bad)

            # Out-of-range parameter
            bad = _model_a_spec()
            bad["materials"]["coat_fur"]["params"]["opacity"] = 1.5
            with self.assertRaisesRegex(ValueError, "outside"):
                run_spec(bad)

            # Unknown region name in a shape
            bad = _model_a_spec()
            bad["textures"]["0102030405060708"]["shapes"][0]["region"] = "nosuchregion"
            with self.assertRaisesRegex(ValueError, "unknown region"):
                run_spec(bad)

            # Missing hand-painted PNG
            bad_b = _model_b_spec("does_not_exist.png")
            with self.assertRaisesRegex(ValueError, "not found"):
                run_spec(bad_b)

            # Wrong-size hand-painted PNG
            wrong = root / "wrong.png"
            Image.new("RGBA", (32, 32), (0, 0, 0, 0)).save(wrong)
            bad_b2 = _model_b_spec(wrong.name)
            with self.assertRaisesRegex(ValueError, "expected 192x192"):
                run_spec(bad_b2)

            # Unknown shader parameter
            bad_sh = _model_a_spec()
            bad_sh["materials"]["coat_fur"]["shader"] = {"sparkle_mode": 1.0}
            with self.assertRaisesRegex(ValueError, "unknown parameter"):
                run_spec(bad_sh)

            # Out-of-range shader parameter on a region
            bad_sh2 = _model_a_spec()
            bad_sh2["textures"]["0102030405060708"]["regions"][0]["shader"] = {"roughness": 0.001}
            with self.assertRaisesRegex(ValueError, "outside"):
                run_spec(bad_sh2)

    def test_shader_materials_bundle_and_limits(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            spec_a = _model_a_spec()
            # Use built-in 'gloss' for optics/eye and override material-level + region-level shader params.
            spec_a["materials"]["smooth_eye"] = {"generator": "gloss"}
            spec_a["materials"]["glove_leather"]["shader"] = {"roughness": 0.42, "specular": 0.60}
            spec_a["textures"]["0102030405060708"]["regions"][2]["shader"] = {"roughness": 0.25}  # metal clasp

            p_a = root / "actor.json"
            p_b = root / "prop.json"
            hand_png = root / "stencil.png"
            Image.new("RGBA", (192, 192), (0, 0, 0, 0)).save(hand_png)
            p_a.write_text(json.dumps(spec_a, indent=2), encoding="utf-8")
            p_b.write_text(json.dumps(_model_b_spec(hand_png.name), indent=2), encoding="utf-8")

            mat_dir_4x = root / "mats_4x"
            mat_dir_1x = root / "mats_1x"
            m4_path = detail_recipe.build_materials_bundle([p_a, p_b], mat_dir_4x)
            m1_path = detail_recipe.build_materials_bundle([p_a, p_b], mat_dir_1x, mask_scale_override=1)

            m4 = json.loads(m4_path.read_text(encoding="utf-8"))
            m1 = json.loads(m1_path.read_text(encoding="utf-8"))
            self.assertEqual(m4["version"], 1)
            self.assertEqual(
                set(m4["textures"].keys()),
                {"0102030405060708", "1112131415161718", "a1a2a3a4a5a6a7a8"},
            )

            body = m4["textures"]["0102030405060708"]
            self.assertEqual(body["mask_size"], [128, 128])
            self.assertEqual(m1["textures"]["0102030405060708"]["mask_size"], [64, 64])
            with Image.open(mat_dir_4x / body["mask"]) as im:
                self.assertEqual(im.mode, "L")
                self.assertEqual(im.size, (128, 128))
                self.assertEqual(set(int(v) for v in np.unique(np.asarray(im))), {0, 1, 2, 3, 4, 5})

            by_name = {r["name"]: r["shader"] for r in body["regions"]}
            # Fur defaults: soft rim sheen, matte
            self.assertGreater(by_name["fur"]["rim_sheen"], 0.2)
            self.assertEqual(by_name["fur"]["metallic"], 0.0)
            # Leather material-level override took effect
            self.assertAlmostEqual(by_name["leather"]["roughness"], 0.42, places=3)
            self.assertAlmostEqual(by_name["leather"]["specular"], 0.60, places=3)
            # Metal region-level override took effect, keeping metallic default
            self.assertAlmostEqual(by_name["metal"]["roughness"], 0.25, places=3)
            self.assertGreater(by_name["metal"]["metallic"], 0.8)
            # Gloss default for smooth_eye: sharp glossy dielectric
            self.assertLess(by_name["eye"]["roughness"], 0.2)
            self.assertGreater(by_name["eye"]["specular"], 0.8)
            self.assertEqual(by_name["eye"]["metallic"], 0.0)

            # Enforce 256-slot limit clearly (1 reserved + 5 + 1 + 3 = 10 slots needed).
            with self.assertRaisesRegex(ValueError, "overflow"):
                detail_recipe.build_materials_bundle([p_a, p_b], root / "mats_small", max_region_slots=8)


if __name__ == "__main__":
    if not HAS_DEPS:
        print("test_detail_layers: skipped (requires numpy and Pillow)")
        raise SystemExit(77)
    unittest.main()
