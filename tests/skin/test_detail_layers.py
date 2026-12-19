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
    import detail_uv_helper  # noqa: E402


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

    def test_uv_island_helper_and_coverage_checks(self):
        # Two disjoint quad islands in UV space: left [0.1..0.4, 0.1..0.4], right [0.6..0.9, 0.5..0.8]
        tris = [
            [[0.10, 0.10], [0.40, 0.10], [0.40, 0.40]],
            [[0.10, 0.10], [0.40, 0.40], [0.10, 0.40]],
            [[0.60, 0.50], [0.90, 0.50], [0.90, 0.80]],
            [[0.60, 0.50], [0.90, 0.80], [0.60, 0.80]],
        ]
        islands = detail_uv_helper.find_uv_islands(tris)
        self.assertEqual(len(islands), 2)
        self.assertEqual(sorted(len(i.triangle_indices) for i in islands), [2, 2])
        for isl in islands:
            self.assertGreaterEqual(len(isl.starter_polygon), 4)
            self.assertLessEqual(len(isl.starter_polygon), 12)

        # Clean spec covering both islands without overlap -> 0 overlaps, 0 uncovered.
        clean_spec = {
            "regions": [
                {"id": 1, "name": "a", "material": "fur"},
                {"id": 2, "name": "b", "material": "metal"},
            ],
            "shapes": [
                {"name": "left_panel", "region": "a", "polygon": [[0.08, 0.08], [0.42, 0.08], [0.42, 0.42], [0.08, 0.42]]},
                {"name": "right_panel", "region": "b", "polygon": [[0.58, 0.48], [0.92, 0.48], [0.92, 0.82], [0.58, 0.82]]},
            ],
        }
        rep_clean = detail_uv_helper.check_spec_coverage("tex0", clean_spec, tris, check_res=256)
        self.assertEqual(rep_clean.total_triangles, 4)
        self.assertEqual(rep_clean.covered_triangles, 4)
        self.assertEqual(rep_clean.uncovered_triangle_indices, [])
        self.assertEqual(rep_clean.overlaps, [])

        # Spec with overlapping shapes and one uncovered island -> both reported cleanly.
        bad_spec = {
            "regions": [
                {"id": 1, "name": "a", "material": "fur"},
                {"id": 2, "name": "b", "material": "metal"},
            ],
            "shapes": [
                {"name": "left_panel", "region": "a", "polygon": [[0.08, 0.08], [0.42, 0.08], [0.42, 0.42], [0.08, 0.42]]},
                {"name": "overlap_patch", "region": "b", "polygon": [[0.30, 0.20], [0.50, 0.20], [0.50, 0.40], [0.30, 0.40]]},
            ],
        }
        rep_bad = detail_uv_helper.check_spec_coverage("tex0", bad_spec, tris, check_res=256)
        self.assertEqual(len(rep_bad.overlaps), 1)
        self.assertEqual(rep_bad.overlaps[0].shape_a, "left_panel")
        self.assertEqual(rep_bad.overlaps[0].shape_b, "overlap_patch")
        self.assertEqual(len(rep_bad.uncovered_triangle_indices), 2)
        self.assertEqual(len(rep_bad.uncovered_by_island), 1)

        with tempfile.TemporaryDirectory() as tmp:
            plot_path = Path(tmp) / "wire.png"
            detail_uv_helper.render_wireframe_plot(
                tris, islands, plot_path, size=256, spec_shapes=clean_spec["shapes"]
            )
            with Image.open(plot_path) as im:
                self.assertEqual(im.mode, "RGB")
                self.assertGreater(im.size[0], 256)

    def test_painted_metal_hide_and_shader_preset(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            spec = {
                "name": "Synthetic Construct",
                "game": "skintest",
                "character": "construct",
                "materials": {
                    "shell": {"generator": "painted_metal", "params": {"opacity": 0.22}},
                    "organic": {"generator": "hide", "params": {"opacity": 0.28}},
                },
                "textures": {
                    "deadbeef01020304": {
                        "label": "construct",
                        "base_size": [64, 64],
                        "scale": 2,
                        "filter": "bilinear",
                        "pad_uv": 0.01,
                        "regions": [
                            {"id": 1, "name": "painted", "material": "shell"},
                            {"id": 2, "name": "bare", "material": "metal"},
                            {"id": 3, "name": "hide", "material": "organic"},
                        ],
                        "shapes": [
                            {"name": "panel", "region": "painted", "polygon": [[0.05, 0.05], [0.45, 0.05], [0.45, 0.45], [0.05, 0.45]]},
                            {"name": "trim", "region": "bare", "polygon": [[0.55, 0.05], [0.95, 0.05], [0.95, 0.45], [0.55, 0.45]]},
                            {"name": "scale_patch", "region": "hide", "polygon": [[0.10, 0.55], [0.90, 0.55], [0.90, 0.95], [0.10, 0.95]]},
                        ],
                    }
                },
            }
            spec_p = root / "construct.json"
            spec_p.write_text(json.dumps(spec), encoding="utf-8")

            # Build recipes and verify painted_metal & hide layers are generated cleanly.
            rec_dir = root / "rec"
            detail_recipe.build_recipes([spec_p], rec_dir)
            skin = json.loads((rec_dir / "skin.json").read_text(encoding="utf-8"))
            overlays = skin["textures"]["deadbeef01020304"]["overlay"]
            self.assertEqual({l["region"] for l in overlays}, {1, 2, 3})

            # Build default materials bundle and verify brushed metal vs painted_metal separation.
            mat_def = root / "mat_def"
            m_def = json.loads(detail_recipe.build_materials_bundle([spec_p], mat_def).read_text(encoding="utf-8"))
            by_name = {r["name"]: r["shader"] for r in m_def["textures"]["deadbeef01020304"]["regions"]}
            self.assertGreater(by_name["bare"]["metallic"], by_name["painted"]["metallic"])
            self.assertLess(by_name["bare"]["roughness"], by_name["painted"]["roughness"])
            self.assertGreater(by_name["hide"]["normal_strength"], 0.05)

            # Build with an external shader preset JSON and verify it overrides defaults cleanly.
            preset_p = root / "strong.json"
            preset_p.write_text(
                json.dumps({"materials": {"painted_metal": {"specular": 1.35, "env_strength": 0.65}, "hide": {"specular": 0.60}}}),
                encoding="utf-8",
            )
            mat_pre = root / "mat_pre"
            m_pre = json.loads(
                detail_recipe.build_materials_bundle([spec_p], mat_pre, shader_preset_path=preset_p).read_text(encoding="utf-8")
            )
            by_pre = {r["name"]: r["shader"] for r in m_pre["textures"]["deadbeef01020304"]["regions"]}
            self.assertAlmostEqual(by_pre["painted"]["specular"], 1.35, places=3)
            self.assertAlmostEqual(by_pre["painted"]["env_strength"], 0.65, places=3)
            self.assertAlmostEqual(by_pre["hide"]["specular"], 0.60, places=3)

            # Invalid shader preset rejected clearly.
            bad_pre = root / "bad_pre.json"
            bad_pre.write_text(json.dumps({"materials": {"not_a_mat": {"specular": 1.0}}}), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "unknown material generator"):
                detail_recipe.build_materials_bundle([spec_p], root / "mat_bad", shader_preset_path=bad_pre)

    def test_polished_metal_vector_features_smooth_curves_and_aux_map(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            spec = {
                "name": "Synthetic Chrome Bot",
                "game": "skintest",
                "character": "bot",
                "textures": {
                    "cafebabe11223344": {
                        "label": "bot",
                        "base_size": [64, 64],
                        "scale": 4,
                        "filter": "bilinear",
                        "pad_uv": 0.008,
                        "regions": [
                            {"id": 1, "name": "chrome", "material": "polished_metal"},
                            {"id": 2, "name": "trim", "material": "painted_metal"},
                            {"id": 3, "name": "plush", "material": "fur"},
                        ],
                        "shapes": [
                            {
                                "name": "dome",
                                "region": "chrome",
                                "smooth": True,
                                "curve_steps": 8,
                                "params": {"flow_deg": 0.0},
                                "polygon": [[0.10, 0.08], [0.50, 0.05], [0.52, 0.48], [0.08, 0.45]],
                            },
                            {
                                "name": "side_trim",
                                "region": "trim",
                                "polygon": [[0.52, 0.06], [0.92, 0.06], [0.92, 0.48], [0.52, 0.48]],
                            },
                            {
                                "name": "plush_collar",
                                "region": "plush",
                                "params": {"flow_deg": 90.0},
                                "polygon": [[0.10, 0.56], [0.90, 0.56], [0.90, 0.92], [0.10, 0.92]],
                            },
                        ],
                        "features": [
                            {
                                "name": "dome_seam",
                                "kind": "seam",
                                "points": [[0.14, 0.25], [0.46, 0.25]],
                                "width": 0.012,
                                "depth": -0.75,
                                "color_opacity": 0.25,
                            },
                            {
                                "name": "eye_bezel",
                                "kind": "bezel",
                                "center": [0.30, 0.16],
                                "radius": 0.06,
                                "width": 0.012,
                                "depth": 0.70,
                            },
                            {
                                "name": "panel_rivets",
                                "kind": "rivet",
                                "positions": [[0.18, 0.36], [0.42, 0.36]],
                                "radius": 0.016,
                                "depth": 0.78,
                            },
                            {
                                "name": "hex_bolt",
                                "kind": "bolt",
                                "pos": [0.62, 0.16],
                                "radius": 0.024,
                                "sides": 6,
                                "depth": 0.80,
                            },
                            {
                                "name": "slotted_screw",
                                "kind": "screw",
                                "pos": [0.80, 0.16],
                                "radius": 0.026,
                                "slot_deg": 30.0,
                                "depth": 0.70,
                            },
                            {
                                "name": "chest_vent",
                                "kind": "louver",
                                "rect": [0.58, 0.26, 0.86, 0.44],
                                "slats": 4,
                                "orientation": "horizontal",
                                "depth": -0.85,
                            },
                            {
                                "name": "collar_stitch",
                                "kind": "stitch",
                                "points": [[0.16, 0.64], [0.84, 0.64]],
                                "pitch": 0.03,
                                "dash": 0.015,
                                "width": 0.006,
                            },
                            {
                                "name": "soft_fold",
                                "kind": "fold",
                                "points": [[0.18, 0.80], [0.82, 0.82]],
                                "width": 0.022,
                                "depth": -0.45,
                            },
                            {
                                "name": "open_mirror_bezel",
                                "kind": "bezel",
                                "closed": False,
                                "points": [[0.12, 0.10], [0.20, 0.10], [0.20, 0.18], [0.12, 0.18]],
                                "width": 0.010,
                                "depth": 0.72,
                            },
                        ],
                    }
                },
            }
            spec_p = root / "bot.json"
            spec_p.write_text(json.dumps(spec), encoding="utf-8")

            rec1 = root / "rec1"
            rec2 = root / "rec2"
            detail_recipe.build_recipes([spec_p], rec1)
            detail_recipe.build_recipes([spec_p], rec2)

            # Deterministic recipes + polished_metal emits ZERO per-region grain layers!
            skin = json.loads((rec1 / "skin.json").read_text(encoding="utf-8"))
            overlays = skin["textures"]["cafebabe11223344"]["overlay"]
            self.assertFalse(any(l.get("region") == 1 for l in overlays), "polished_metal must emit zero grain overlays")
            feat_layers = [l for l in overlays if "features_" in l["file"]]
            self.assertTrue(feat_layers, "expected thin drawn-feature shading overlays")
            for name in sorted(p.name for p in rec1.iterdir()):
                self.assertEqual((rec1 / name).read_bytes(), (rec2 / name).read_bytes())

            # Plain spot inside polished_metal dome (u=0.22, v=0.14 -> pixel 56, 36) must stay 100% transparent in feature shading.
            dark_l = next(l for l in feat_layers if l["blend"] == "multiply")
            dark_rgba = np.asarray(Image.open(rec1 / dark_l["file"]).convert("RGBA"))
            self.assertEqual(int(dark_rgba[36, 56, 3]), 0)
            # Seam pixel at (u=0.30, v=0.25 -> pixel 77, 64) must have non-zero thin shading.
            self.assertGreater(int(dark_rgba[64, 77, 3]), 15)

            # Materials bundle emits compact 2-channel LA aux/<hash>.png: L=height, A=soft-border flag.
            mat_dir = root / "mats"
            manifest = json.loads(detail_recipe.build_materials_bundle([spec_p], mat_dir).read_text(encoding="utf-8"))
            tex_m = manifest["textures"]["cafebabe11223344"]
            self.assertEqual(tex_m["aux"], "aux/cafebabe11223344.png")
            aux_im = Image.open(mat_dir / tex_m["aux"])
            self.assertEqual(aux_im.mode, "LA")
            aux = np.asarray(aux_im)
            self.assertEqual(aux.shape, (256, 256, 2))

            # Height channel: plain chrome pixel is flat (128); seam is recessed (<100); rivet center is raised (>165).
            self.assertEqual(int(aux[36, 56, 0]), 128)
            self.assertLess(int(aux[64, 77, 0]), 100)
            self.assertGreater(int(aux[int(0.36 * 256), int(0.18 * 256), 0]), 165)

            # Open bezel (closed=False) draws its right edge (u=0.20, v=0.14) and leaves the open left edge (u=0.12, v=0.14) flat (128).
            self.assertGreater(int(aux[int(0.14 * 256), int(0.20 * 256), 0]), 165)
            self.assertEqual(int(aux[int(0.14 * 256), int(0.12 * 256), 0]), 128)

            # Soft-border channel: deep interior is 255, boundary between chrome (u~0.51) and trim (u=0.52) has 0.
            self.assertEqual(int(aux[36, 56, 1]), 255)
            self.assertEqual(int(aux[64, int(0.52 * 256), 1]), 0)

            # New shader params present and well-separated.
            by_name = {r["name"]: r["shader"] for r in tex_m["regions"]}
            self.assertGreater(by_name["chrome"]["metallic"], 0.9)
            self.assertLess(by_name["chrome"]["roughness"], 0.2)
            self.assertEqual(by_name["chrome"]["normal_strength"], 0.0)
            self.assertGreater(by_name["chrome"]["height_strength"], 0.8)
            self.assertNotIn("fur_weight", by_name["plush"])
            self.assertEqual(by_name["plush"]["aniso_strength"], 0.0)
            self.assertGreater(by_name["plush"]["rim_sheen"], 0.8)
            self.assertGreater(by_name["plush"]["height_strength"], 0.5)

            # Reject unknown feature kind cleanly.
            bad_spec = json.loads(spec_p.read_text(encoding="utf-8"))
            bad_spec["textures"]["cafebabe11223344"]["features"].append({"kind": "laser_beam"})
            bad_p = root / "bad_feat.json"
            bad_p.write_text(json.dumps(bad_spec), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "unknown kind"):
                detail_recipe.build_recipes([bad_p], root / "rec_bad")

    def test_parametric_shapes_contour_outlines_and_alignment_inspector(self):
        # 1. Ellipse and rounded-rect primitives rasterise cleanly via detail_mask.
        tex_cfg = {
            "base_size": [64, 64],
            "scale": 2,
            "pad_uv": 0.01,
            "regions": [
                {"id": 1, "name": "cloth", "material": "cloth"},
                {"id": 2, "name": "pad", "material": "rubber"},
                {"id": 3, "name": "rivet", "material": "polished_metal"},
            ],
            "shapes": [
                {"name": "base_panel", "region": "cloth", "rect": [0.05, 0.05, 0.95, 0.95]},
                {"name": "rounded_pad", "region": "pad", "rect": [0.55, 0.15, 0.85, 0.45], "corner_radius": 0.05},
                {"name": "stud", "region": "rivet", "ellipse": {"center": [0.25, 0.50], "radii": [0.08, 0.06], "steps": 24}},
            ],
        }
        rmap, unpad, _, by_id, _ = detail_mask.rasterise_texture(tex_cfg)
        self.assertEqual(rmap.shape, (128, 128))
        self.assertEqual(set(int(v) for v in np.unique(rmap)), {0, 1, 2, 3})
        # Center of rounded pad -> region 2, corner of rounded pad -> stays region 1 due to corner_radius.
        self.assertEqual(int(unpad[int(0.30 * 128), int(0.70 * 128)]), 2)
        self.assertEqual(int(unpad[int(0.155 * 128), int(0.555 * 128)]), 1)
        # Center of ellipse stud -> region 3.
        self.assertEqual(int(unpad[int(0.50 * 128), int(0.25 * 128)]), 3)

        # Reject shapes declaring multiple geometry keys.
        with self.assertRaisesRegex(ValueError, "only one of"):
            detail_mask.expand_shape_polygon({
                "name": "ambiguous",
                "rect": [0.1, 0.1, 0.5, 0.5],
                "ellipse": {"center": [0.3, 0.3], "radius": 0.1},
            })

        # 2. Concave L-shaped UV island: 'contour' mode preserves the notch unlike 'hull'.
        l_tris = [
            [[0.10, 0.10], [0.35, 0.10], [0.35, 0.80]],
            [[0.10, 0.10], [0.35, 0.80], [0.10, 0.80]],
            [[0.35, 0.55], [0.85, 0.55], [0.85, 0.80]],
            [[0.35, 0.55], [0.85, 0.80], [0.35, 0.80]],
        ]
        isl_hull = detail_uv_helper.find_uv_islands(l_tris, outline_mode="hull")[0]
        isl_cont = detail_uv_helper.find_uv_islands(l_tris, outline_mode="contour", max_verts=16)[0]
        hull_m = detail_uv_helper._rasterise_uv_polygon(isl_hull.starter_polygon, 256, 256)
        cont_m = detail_uv_helper._rasterise_uv_polygon(isl_cont.starter_polygon, 256, 256)
        # Inner notch point (0.55, 0.42): hull covers it (below diagonal from (0.35,0.10) to (0.85,0.55)), contour leaves it empty.
        self.assertTrue(bool(hull_m[int(0.42 * 256), int(0.55 * 256)]))
        self.assertFalse(bool(cont_m[int(0.42 * 256), int(0.55 * 256)]))

        # 3. Coverage check recognises nested sub-regions and supports parametric shapes.
        rep = detail_uv_helper.check_spec_coverage("synth", tex_cfg, l_tris, check_res=256)
        self.assertEqual(rep.covered_triangles, 4)
        self.assertEqual(rep.uncovered_triangle_indices, [])
        self.assertEqual(len(rep.overlaps), 2)
        self.assertTrue(all(ov.nested for ov in rep.overlaps))

        # 4. Alignment diagnostic plot renders side-by-side PNG on a synthetic texture.
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            tex_p = root / "synth.png"
            Image.new("RGB", (64, 64), (110, 130, 140)).save(tex_p)
            out_p = root / "inspect.png"
            detail_uv_helper.render_alignment_plot(tex_p, tex_cfg, l_tris, out_p, size=256, title="synthetic check")
            with Image.open(out_p) as im:
                self.assertEqual(im.mode, "RGB")
                self.assertGreater(im.size[0], 512)
                self.assertGreater(im.size[1], 256)

    def test_material_micro_height_and_shader_separation(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            # Synthetic swatch board covering flat and micro-relief materials plus vector features.
            spec = {
                "name": "Synthetic Material Board",
                "game": "skintest",
                "character": "swatch",
                "textures": {
                    "fedcba9876543210": {
                        "label": "board",
                        "base_size": [64, 64],
                        "scale": 4,
                        "filter": "bilinear",
                        "pad_uv": 0.008,
                        "regions": [
                            {"id": 1, "name": "polished", "material": "polished_metal"},
                            {"id": 2, "name": "brushed", "material": "metal"},
                            {"id": 3, "name": "enamel", "material": "painted_metal"},
                            {"id": 4, "name": "lens", "material": "gloss"},
                            {"id": 5, "name": "fur_patch", "material": "fur"},
                            {"id": 6, "name": "leather_patch", "material": "leather"},
                            {"id": 7, "name": "cloth_patch", "material": "cloth"},
                            {"id": 8, "name": "rubber_patch", "material": "rubber"},
                            {"id": 9, "name": "wood_patch", "material": "wood"},
                            {"id": 10, "name": "hide_patch", "material": "hide"},
                            {"id": 11, "name": "pad_patch", "material": "pad"},
                            {"id": 12, "name": "plain_none", "material": "none"},
                        ],
                        "shapes": [
                            {"name": "s_polished", "region": "polished", "rect": [0.02, 0.02, 0.23, 0.30]},
                            {"name": "s_brushed", "region": "brushed", "rect": [0.27, 0.02, 0.48, 0.30]},
                            {"name": "s_enamel", "region": "enamel", "rect": [0.52, 0.02, 0.73, 0.30]},
                            {"name": "s_lens", "region": "lens", "rect": [0.77, 0.02, 0.98, 0.30]},
                            {"name": "s_fur", "region": "fur_patch", "params": {"flow_deg": 90.0}, "rect": [0.02, 0.35, 0.23, 0.63]},
                            {"name": "s_leather", "region": "leather_patch", "rect": [0.27, 0.35, 0.48, 0.63]},
                            {"name": "s_cloth", "region": "cloth_patch", "rect": [0.52, 0.35, 0.73, 0.63]},
                            {"name": "s_rubber", "region": "rubber_patch", "params": {"tread_period": 12.0}, "rect": [0.77, 0.35, 0.98, 0.63]},
                            {"name": "s_wood", "region": "wood_patch", "params": {"flow_deg": 0.0}, "rect": [0.02, 0.68, 0.23, 0.96]},
                            {"name": "s_hide", "region": "hide_patch", "rect": [0.27, 0.68, 0.48, 0.96]},
                            {"name": "s_pad", "region": "pad_patch", "rect": [0.52, 0.68, 0.73, 0.96]},
                            {"name": "s_none", "region": "plain_none", "rect": [0.77, 0.68, 0.98, 0.96]},
                        ],
                        "features": [
                            {
                                "name": "fur_deep_seam",
                                "kind": "seam",
                                "points": [[0.06, 0.49], [0.19, 0.49]],
                                "width": 0.014,
                                "depth": -0.80,
                            },
                            {
                                "name": "leather_rivet",
                                "kind": "rivet",
                                "positions": [[0.375, 0.49]],
                                "radius": 0.020,
                                "depth": 0.85,
                            },
                        ],
                    }
                },
            }
            spec_p = root / "board.json"
            spec_p.write_text(json.dumps(spec), encoding="utf-8")

            mat1 = root / "mat1"
            mat2 = root / "mat2"
            m1_p = detail_recipe.build_materials_bundle([spec_p], mat1)
            m2_p = detail_recipe.build_materials_bundle([spec_p], mat2)

            # Determinism of materials.json and aux PNG.
            self.assertEqual(m1_p.read_bytes(), m2_p.read_bytes())
            self.assertEqual(
                (mat1 / "aux/fedcba9876543210.png").read_bytes(),
                (mat2 / "aux/fedcba9876543210.png").read_bytes(),
            )

            manifest = json.loads(m1_p.read_text(encoding="utf-8"))
            tex_m = manifest["textures"]["fedcba9876543210"]
            mask = np.asarray(Image.open(mat1 / tex_m["mask"]))
            aux = np.asarray(Image.open(mat1 / tex_m["aux"]))
            height_u8 = aux[..., 0]

            # Flat materials MUST remain 100% flat (128) on plain areas.
            for rid, name in (
                (1, "polished_metal"),
                (2, "metal"),
                (3, "painted_metal"),
                (4, "gloss"),
                (11, "pad"),
                (12, "none"),
            ):
                vals = height_u8[mask == rid]
                self.assertTrue(np.all(vals == 128), f"{name} (region {rid}) must stay flat 128, got {np.unique(vals)}")
                self.assertIsNone(
                    detail_materials.generate_material_micro_height(name, [], mask, rid, "fedcba9876543210")
                )

            # Relief materials populate clean, band-limited micro-height centered near 128.
            for rid, name, max_dev in (
                (5, "fur", 40),
                (6, "leather", 28),
                (7, "cloth", 24),
                (8, "rubber", 30),
                (9, "wood", 36),
                (10, "hide", 33),
            ):
                # Sample interior away from the two placed vector features.
                ys, xs = np.where(mask == rid)
                # Exclude the feature band around v=0.49 (y ~ 125) for fur (5) and leather (6).
                if rid in (5, 6):
                    keep = np.abs(ys - int(0.49 * 256)) > 16
                    ys, xs = ys[keep], xs[keep]
                vals = height_u8[ys, xs].astype(np.float32)
                self.assertGreater(float(vals.std()), 3.0, f"{name} micro-height should have visible relief")
                self.assertLess(abs(float(vals.mean()) - 128.0), 6.0, f"{name} micro-height should stay zero-centered")
                self.assertLessEqual(float(np.max(np.abs(vals - 128.0))), float(max_dev), f"{name} exceeded amplitude clip")

            # Vector features inside fur & leather MUST take priority (never overwritten by micro-height).
            seam_h = int(height_u8[int(0.49 * 256), int(0.125 * 256)])
            rivet_h = int(height_u8[int(0.49 * 256), int(0.375 * 256)])
            self.assertLess(seam_h, 60, f"vector seam in fur was overwritten (got {seam_h})")
            self.assertGreater(rivet_h, 200, f"vector rivet in leather was overwritten (got {rivet_h})")

            # Compatibility wrapper generate_fur_root_height matches generate_material_micro_height('fur', ...).
            fur_shapes = [{"name": "s_fur", "mask": mask == 5, "params": {"flow_deg": 90.0}}]
            h_wrap = detail_materials.generate_fur_root_height(fur_shapes, mask, 5, "fedcba9876543210")
            h_gen = detail_materials.generate_material_micro_height("fur", fur_shapes, mask, 5, "fedcba9876543210")
            self.assertIsNotNone(h_gen)
            self.assertTrue(np.array_equal(h_wrap, h_gen))

            # Verify calibrated shader profile separation (polished_metal unchanged).
            by_name = {r["name"]: r["shader"] for r in tex_m["regions"]}
            self.assertEqual(by_name["polished"], {
                "roughness": 0.16, "specular": 1.6, "f0": 0.04, "metallic": 0.96,
                "rim_sheen": 0.0, "rim_power": 3.0, "env_strength": 1.45,
                "normal_strength": 0.0, "aniso_strength": 0.0, "height_strength": 1.0,
            })
            self.assertLess(by_name["lens"]["roughness"], by_name["polished"]["roughness"])
            self.assertGreater(by_name["leather_patch"]["specular"], by_name["rubber_patch"]["specular"])
            self.assertGreater(by_name["rubber_patch"]["specular"], by_name["cloth_patch"]["specular"])
            self.assertGreater(by_name["fur_patch"]["rim_sheen"], by_name["cloth_patch"]["rim_sheen"])
            self.assertEqual(by_name["fur_patch"]["aniso_strength"], 0.0)
            self.assertGreater(by_name["brushed"]["aniso_strength"], 0.4)


if __name__ == "__main__":
    if not HAS_DEPS:
        print("test_detail_layers: skipped (requires numpy and Pillow)")
        raise SystemExit(77)
    unittest.main()
