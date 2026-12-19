#!/usr/bin/env python3
"""General detail-layer recipe builder (masks, procedural layers, hand-painted layers, skin.json).

Reads one or more model data files (JSON), validates all material names,
parameters, UV polygons and optional hand-painted PNG overlays, generates the
region masks and procedural layers into an output recipe folder, and writes
skin.json using make_layers.py.

Contains no game names, model names, hashes, or special cases.
Requires Python 3 with numpy and Pillow.
"""
from __future__ import annotations

import argparse
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Any

import numpy as np
from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from detail_features import rasterise_features  # noqa: E402
from detail_mask import (  # noqa: E402
    build_aux_rg,
    expand_shape_polygon,
    mask_to_rgba,
    rasterise_texture,
    resolve_region_ref,
    validate_mask,
)
from detail_materials import (  # noqa: E402
    LayerOutput,
    generate_material_micro_height,
    render_seam_lines_for_region,
    resolve_material,
    resolve_shader_params,
    validate_params,
    validate_shader_preset,
)

DEFAULT_MAKE_LAYERS = HERE / "make_layers.py"
VALID_BLENDS = ("normal", "multiply", "screen", "overlay", "add")
HEX16_RE = re.compile(r"^[0-9a-fA-F]{16}$")
MAX_REGION_SLOTS = 256


def _load_hand_layers(
    tex_entry: dict,
    spec_dir: Path,
    out_dir: Path,
    label: str,
    width: int,
    height: int,
    by_id: dict[int, dict],
    name_to_id: dict[str, int],
) -> tuple[list[dict], list[dict]]:
    """Validate and copy hand-painted PNG overlays into out_dir.

    Returns (before_layers, after_layers) ready for make_layers.py.
    """
    raw = tex_entry.get("hand_layers", [])
    if not isinstance(raw, list):
        raise ValueError(f"texture '{label}': hand_layers must be a list")

    before: list[dict] = []
    after: list[dict] = []

    for idx, item in enumerate(raw):
        if not isinstance(item, dict):
            raise ValueError(f"texture '{label}': hand_layers[{idx}] must be an object")
        rel = item.get("file")
        if not isinstance(rel, str) or not rel.strip():
            raise ValueError(f"texture '{label}': hand_layers[{idx}] missing 'file'")
        src = (spec_dir / rel).resolve()
        if not src.is_file():
            raise ValueError(f"texture '{label}': hand_layers[{idx}] file not found: {src}")
        with Image.open(src) as im:
            if im.size != (width, height):
                raise ValueError(
                    f"texture '{label}': hand_layers[{idx}] ({rel}) is {im.size[0]}x{im.size[1]}, "
                    f"expected {width}x{height}"
                )

        blend = item.get("blend", "normal")
        if blend not in VALID_BLENDS:
            raise ValueError(f"texture '{label}': hand_layers[{idx}] unknown blend '{blend}'")

        opacity = item.get("opacity", 1.0)
        if not isinstance(opacity, (int, float)) or isinstance(opacity, bool) or not 0.0 <= float(opacity) <= 1.0:
            raise ValueError(f"texture '{label}': hand_layers[{idx}] opacity outside 0..1")

        order = item.get("order", "after")
        if order not in ("before", "after"):
            raise ValueError(f"texture '{label}': hand_layers[{idx}] order must be 'before' or 'after'")

        region_id: int | None = None
        if "region" in item and item["region"] is not None:
            region_id = resolve_region_ref(item["region"], by_id, name_to_id)

        dest_name = f"{label}_hand_{idx}_{Path(rel).name}"
        shutil.copyfile(src, out_dir / dest_name)
        entry: dict[str, Any] = {
            "file": dest_name,
            "blend": blend,
            "opacity": float(opacity),
        }
        if region_id is not None:
            entry["region"] = region_id
        (before if order == "before" else after).append(entry)

    return before, after


def build_texture_recipe(
    tex_hash: str,
    tex_entry: dict,
    spec_materials: dict[str, dict],
    spec_dir: Path,
    out_dir: Path,
    scale_override: int | None = None,
) -> dict[str, Any]:
    """Generate mask and all layers for one texture entry into out_dir."""
    key = tex_hash.lower()
    if not HEX16_RE.fullmatch(key):
        raise ValueError(f"texture key '{tex_hash}' must be 16 hexadecimal digits")

    label = str(tex_entry.get("label", key))
    if any(c in label for c in ("/", "\\", ":", "..", " ")):
        raise ValueError(f"texture '{key}': invalid label '{label}'")

    flt = tex_entry.get("filter", "bilinear")
    if flt not in ("nearest", "bilinear"):
        raise ValueError(f"texture '{label}': unknown filter '{flt}'")

    region_map, unpadded_region_map, shape_map, by_id, name_to_id = rasterise_texture(
        tex_entry, scale=scale_override
    )
    validate_mask(region_map, set(by_id.keys()))
    height, width = region_map.shape
    bw, bh = tex_entry["base_size"]
    sc = width // bw

    out_dir.mkdir(parents=True, exist_ok=True)
    mask_name = f"{label}_mask.png"
    mask_to_rgba(region_map).save(out_dir / mask_name, compress_level=6)

    # Precompute unpadded binary mask per shape for exact contour seams & interior fade.
    shapes = tex_entry["shapes"]
    shape_unpadded: list[np.ndarray] = []
    for shape in shapes:
        poly_uv = expand_shape_polygon(shape)
        poly_px = [(u * width, v * height) for u, v in poly_uv]
        tmp = Image.new("L", (width, height), 0)
        ImageDraw.Draw(tmp).polygon(poly_px, fill=255)
        shape_unpadded.append(np.asarray(tmp) > 0)

    # Group shapes by (region_id, generator_name) while merging material -> region -> shape params.
    # Within a region, shapes may override parameters (and even material if desired).
    region_groups: dict[tuple[int, str], tuple[Any, dict[str, Any], list[dict]]] = {}
    for idx, shape in enumerate(shapes):
        rid = resolve_region_ref(shape["region"], by_id, name_to_id)
        if rid == 0:
            continue
        reg_decl = by_id[rid]
        mat_name = shape.get("material", reg_decl["material"])
        gen, mat_defaults = resolve_material(mat_name, spec_materials)

        # Merge defaults -> region params -> shape params, validating at each layer.
        merged_reg = dict(mat_defaults)
        if reg_decl["params"] and mat_name == reg_decl["material"]:
            reg_valid = validate_params(
                {**merged_reg, **reg_decl["params"]},
                gen.params,
                f"texture '{label}' region '{reg_decl['name']}'",
            )
            merged_reg = reg_valid

        shape_raw = shape.get("params", {})
        if not isinstance(shape_raw, dict):
            raise ValueError(f"texture '{label}' shape '{shape.get('name', idx)}': params must be an object")
        merged_shape = validate_params(
            {**merged_reg, **shape_raw},
            gen.params,
            f"texture '{label}' shape '{shape.get('name', idx)}'",
        )

        gkey = (rid, gen.name)
        if gkey not in region_groups:
            region_groups[gkey] = (gen, merged_reg, [])
        region_groups[gkey][2].append({
            "name": str(shape.get("name", f"shape_{idx}")),
            "mask": shape_map == idx,
            "unpadded_mask": shape_unpadded[idx],
            "params": merged_shape,
        })

    # Validate region declarations that have no shapes (still catch typos in material/params/shader).
    for rid, reg_decl in sorted(by_id.items()):
        if rid == 0:
            continue
        gen, mat_defaults = resolve_material(reg_decl["material"], spec_materials)
        if reg_decl["params"]:
            validate_params(
                {**mat_defaults, **reg_decl["params"]},
                gen.params,
                f"texture '{label}' region '{reg_decl['name']}'",
            )
        resolve_shader_params(
            reg_decl["material"],
            spec_materials,
            reg_decl.get("shader"),
            context=f"texture '{label}' region '{reg_decl['name']}'",
        )

    # Group explicit seam_lines by region_id.
    seams_by_region: dict[int, list[dict]] = {}
    raw_seams = tex_entry.get("seam_lines", [])
    if not isinstance(raw_seams, list):
        raise ValueError(f"texture '{label}': seam_lines must be a list")
    for idx, line in enumerate(raw_seams):
        if not isinstance(line, dict) or "region" not in line:
            raise ValueError(f"texture '{label}': seam_lines[{idx}] must be an object with 'region'")
        rid = resolve_region_ref(line["region"], by_id, name_to_id)
        seams_by_region.setdefault(rid, []).append(line)

    # Hand-painted overlays (optional, validated & copied).
    hand_before, hand_after = _load_hand_layers(
        tex_entry, spec_dir, out_dir, label, width, height, by_id, name_to_id
    )

    # Generate procedural layers in deterministic region-ID order.
    proc_layers: list[dict] = []
    used_filenames: set[str] = {mask_name} | {l["file"] for l in hand_before + hand_after}

    def save_layer_output(lo: LayerOutput, reg_name: str) -> None:
        fname = f"{label}_{reg_name}_{lo.suffix}"
        if fname in used_filenames:
            n = 2
            stem, ext = Path(fname).stem, Path(fname).suffix
            while f"{stem}_{n}{ext}" in used_filenames:
                n += 1
            fname = f"{stem}_{n}{ext}"
        used_filenames.add(fname)
        lo.image.save(out_dir / fname, compress_level=6)
        proc_layers.append({
            "file": fname,
            "blend": lo.blend,
            "opacity": lo.opacity,
            "region": lo.region_id,
        })

    for rid in sorted(by_id.keys()):
        if rid == 0:
            continue
        reg_name = by_id[rid]["name"]
        # Emit all generators used by shapes in this region.
        matching = sorted(k for k in region_groups if k[0] == rid)
        for gkey in matching:
            gen, rparams, group_shapes = region_groups[gkey]
            outputs = gen.generate(group_shapes, region_map, unpadded_region_map, rid, key, rparams)
            for lo in outputs:
                save_layer_output(lo, reg_name)
        # Emit explicit seam_lines for this region.
        if rid in seams_by_region:
            for lo in render_seam_lines_for_region(seams_by_region[rid], region_map, rid, reg_name):
                save_layer_output(lo, reg_name)

    # Emit thin colour shading from vector drawn features (plain areas stay 100% transparent).
    _, feat_dark, feat_hi = rasterise_features(tex_entry, width, height, region_map, by_id, name_to_id)
    if feat_dark is not None:
        fname = f"{label}_features_dark.png"
        used_filenames.add(fname)
        feat_dark.save(out_dir / fname, compress_level=6)
        proc_layers.append({"file": fname, "blend": "multiply", "opacity": 1.0})
    if feat_hi is not None:
        fname = f"{label}_features_hi.png"
        used_filenames.add(fname)
        feat_hi.save(out_dir / fname, compress_level=6)
        proc_layers.append({"file": fname, "blend": "screen", "opacity": 1.0})

    all_layers = hand_before + proc_layers + hand_after
    if not all_layers:
        raise ValueError(f"texture '{label}' ({key}): generated zero layers")

    return {
        "texture": key,
        "label": label,
        "base_size": (bw, bh),
        "scale": sc,
        "filter": flt,
        "mask": mask_name,
        "layers": all_layers,
    }


def build_recipes(
    spec_paths: list[Path],
    out_dir: Path,
    scale_override: int | None = None,
    textures_filter: list[str] | None = None,
    make_layers_script: Path = DEFAULT_MAKE_LAYERS,
) -> Path:
    """Build masks, layers, and a combined skin.json from one or more data files."""
    if not spec_paths:
        raise ValueError("at least one --spec data file is required")

    filter_set = {t.lower() for t in textures_filter} if textures_filter else None
    out_dir.mkdir(parents=True, exist_ok=True)
    skin_path = out_dir / "skin.json"
    if skin_path.exists():
        skin_path.unlink()

    first_spec = json.loads(spec_paths[0].read_text(encoding="utf-8"))
    meta: dict[str, Any] = {
        "name": first_spec.get("name", "Detail Layers"),
        "character": first_spec.get("character", "hero"),
        "textures": {},
    }
    if "game" in first_spec:
        meta["game"] = first_spec["game"]
    skin_path.write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")

    seen_hashes: set[str] = set()
    built_count = 0

    for spec_path in spec_paths:
        spec = json.loads(spec_path.read_text(encoding="utf-8"))
        if not isinstance(spec, dict) or not isinstance(spec.get("textures"), dict):
            raise ValueError(f"{spec_path}: must be a JSON object with a 'textures' object")
        spec_materials = spec.get("materials", {})
        if not isinstance(spec_materials, dict):
            raise ValueError(f"{spec_path}: 'materials' must be an object")

        for tex_hash, tex_entry in spec["textures"].items():
            key = tex_hash.lower()
            if filter_set is not None and key not in filter_set:
                continue
            if key in seen_hashes:
                raise ValueError(f"duplicate texture hash '{key}' across spec files")
            seen_hashes.add(key)

            info = build_texture_recipe(
                key,
                tex_entry,
                spec_materials=spec_materials,
                spec_dir=spec_path.parent,
                out_dir=out_dir,
                scale_override=scale_override,
            )
            bw, bh = info["base_size"]
            cmd = [
                sys.executable,
                str(make_layers_script),
                "--out", str(out_dir),
                "--texture", info["texture"],
                "--size", f"{bw}x{bh}",
                "--scale", str(info["scale"]),
                "--filter", info["filter"],
                "--mask", info["mask"],
            ]
            for layer in info["layers"]:
                spec_str = f"{layer['file']}:{layer['blend']}:{layer['opacity']}"
                if "region" in layer:
                    spec_str += f":{layer['region']}"
                cmd.extend(["--layer", spec_str])
            subprocess.run(cmd, check=True)
            built_count += 1

    if built_count == 0:
        raise ValueError("no textures matched the selection")
    return skin_path


def build_materials_bundle(
    spec_paths: list[Path],
    out_dir: Path,
    mask_scale_override: int | None = None,
    textures_filter: list[str] | None = None,
    max_region_slots: int = MAX_REGION_SLOTS,
    shader_preset_path: Path | None = None,
) -> Path:
    """Write standalone region masks and materials.json (zero game pixels, usable without detail textures).

    Output layout:
      <out_dir>/materials.json
      <out_dir>/masks/<hash>.png  (single-channel 8-bit grayscale, byte = region ID 0..255)
    """
    if not spec_paths:
        raise ValueError("at least one --spec data file is required")
    if max_region_slots < 2 or max_region_slots > MAX_REGION_SLOTS:
        raise ValueError(f"max_region_slots must be in 2..{MAX_REGION_SLOTS}, got {max_region_slots}")

    shader_preset: dict[str, dict[str, float]] = {}
    if shader_preset_path is not None:
        raw_preset = json.loads(shader_preset_path.read_text(encoding="utf-8"))
        shader_preset = validate_shader_preset(raw_preset, context=f"shader preset '{shader_preset_path}'")

    filter_set = {t.lower() for t in textures_filter} if textures_filter else None
    masks_dir = out_dir / "masks"
    masks_dir.mkdir(parents=True, exist_ok=True)
    aux_dir = out_dir / "aux"
    aux_dir.mkdir(parents=True, exist_ok=True)

    seen_hashes: set[str] = set()
    textures_out: dict[str, Any] = {}
    used_slots = 1  # slot 0 is reserved for neutral/unmapped

    for spec_path in spec_paths:
        spec = json.loads(spec_path.read_text(encoding="utf-8"))
        if not isinstance(spec, dict) or not isinstance(spec.get("textures"), dict):
            raise ValueError(f"{spec_path}: must be a JSON object with a 'textures' object")
        spec_materials = spec.get("materials", {})
        if not isinstance(spec_materials, dict):
            raise ValueError(f"{spec_path}: 'materials' must be an object")

        for tex_hash, tex_entry in spec["textures"].items():
            key = tex_hash.lower()
            if not HEX16_RE.fullmatch(key):
                raise ValueError(f"texture key '{tex_hash}' must be 16 hexadecimal digits")
            if filter_set is not None and key not in filter_set:
                continue
            if key in seen_hashes:
                raise ValueError(f"duplicate texture hash '{key}' across spec files")
            seen_hashes.add(key)

            label = str(tex_entry.get("label", key))
            region_map, unpadded_region_map, shape_map, by_id, name_to_id = rasterise_texture(
                tex_entry, scale=mask_scale_override
            )
            validate_mask(region_map, set(by_id.keys()))
            height, width = region_map.shape
            bw, bh = tex_entry["base_size"]

            # Precompute unpadded binary mask per shape for smooth interior edge feathering.
            shapes = tex_entry["shapes"]
            shape_unpadded: list[np.ndarray] = []
            for shape in shapes:
                poly_uv = expand_shape_polygon(shape)
                poly_px = [(u * width, v * height) for u, v in poly_uv]
                tmp = Image.new("L", (width, height), 0)
                ImageDraw.Draw(tmp).polygon(poly_px, fill=255)
                shape_unpadded.append(np.asarray(tmp) > 0)

            # Collect shapes by (region_id, generator_name) for procedural micro-relief height.
            shapes_by_group: dict[tuple[int, str], list[dict]] = {}
            for idx, shape in enumerate(shapes):
                rid = resolve_region_ref(shape["region"], by_id, name_to_id)
                if rid == 0:
                    continue
                reg_decl = by_id[rid]
                mat_name = shape.get("material", reg_decl["material"])
                gen, mat_defaults = resolve_material(mat_name, spec_materials)
                merged_p = dict(mat_defaults)
                if reg_decl["params"] and mat_name == reg_decl["material"]:
                    merged_p = validate_params(
                        {**merged_p, **reg_decl["params"]},
                        gen.params,
                        f"texture '{label}' region '{reg_decl['name']}'",
                    )
                shape_raw = shape.get("params", {})
                if shape_raw:
                    merged_p = validate_params(
                        {**merged_p, **shape_raw},
                        gen.params,
                        f"texture '{label}' shape '{shape.get('name', idx)}'",
                    )
                shapes_by_group.setdefault((rid, gen.name), []).append({
                    "name": str(shape.get("name", f"shape_{idx}")),
                    "mask": shape_map == idx,
                    "unpadded_mask": shape_unpadded[idx],
                    "params": merged_p,
                })

            height_delta, _, _ = rasterise_features(tex_entry, width, height, region_map, by_id, name_to_id)
            plain_base = np.abs(height_delta) < 1e-3
            for (g_rid, g_name), g_shapes in sorted(shapes_by_group.items()):
                micro_h = generate_material_micro_height(
                    g_name, g_shapes, region_map, g_rid, key,
                    unpadded_region_map=unpadded_region_map,
                )
                if micro_h is None:
                    continue
                g_mask = np.zeros((height, width), dtype=bool)
                for gs in g_shapes:
                    g_mask |= gs["mask"]
                apply_m = plain_base & (region_map == g_rid) & g_mask
                height_delta = np.where(apply_m, micro_h, height_delta)

            regions_out: list[dict[str, Any]] = []
            max_rid = 0
            for rid in sorted(by_id.keys()):
                if rid == 0:
                    continue
                reg_decl = by_id[rid]
                shader = resolve_shader_params(
                    reg_decl["material"],
                    spec_materials,
                    reg_decl.get("shader"),
                    context=f"texture '{label}' region '{reg_decl['name']}'",
                    shader_preset=shader_preset,
                )
                max_rid = max(max_rid, rid)
                regions_out.append({
                    "id": rid,
                    "name": reg_decl["name"],
                    "material": reg_decl["material"],
                    "shader": {k: round(v, 4) for k, v in shader.items()},
                })

            if not regions_out:
                continue

            # Each texture consumes max_rid slots (indexed by table_base + rid, 1..max_rid).
            if used_slots + max_rid > max_region_slots:
                raise ValueError(
                    f"region material table overflow at texture '{label}' ({key}): "
                    f"needs {max_rid} slots (max id {max_rid}), {used_slots}/{max_region_slots} already used"
                )
            used_slots += max_rid

            mask_rel = f"masks/{key}.png"
            Image.fromarray(region_map, mode="L").save(out_dir / mask_rel, compress_level=6)
            aux_rel = f"aux/{key}.png"
            aux_img = build_aux_rg(region_map, height_delta=height_delta, border_radius_px=2)
            aux_img.save(out_dir / aux_rel, compress_level=6)
            textures_out[key] = {
                "label": label,
                "mask": mask_rel,
                "aux": aux_rel,
                "base_size": [int(bw), int(bh)],
                "mask_size": [int(width), int(height)],
                "regions": regions_out,
            }

    if not textures_out:
        raise ValueError("no textures with material regions matched the selection")

    manifest = {
        "version": 1,
        "textures": textures_out,
    }
    manifest_path = out_dir / "materials.json"
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    return manifest_path


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--spec", type=Path, action="append", required=True,
                        help="path to a model detail-layers JSON data file (repeatable)")
    parser.add_argument("--out", type=Path, default=None,
                        help="output recipe directory for masks, layers, and skin.json")
    parser.add_argument("--materials-out", type=Path, default=None,
                        help="optional output directory for standalone region masks and materials.json")
    parser.add_argument("--materials-only", action="store_true",
                        help="write only standalone region masks and materials.json (requires --materials-out or --out)")
    parser.add_argument("--scale", type=int, choices=range(1, 9), default=None,
                        help="override upscale factor (1..8) for all textures")
    parser.add_argument("--mask-scale", type=int, choices=range(1, 9), default=None,
                        help="override rasterisation scale (1..8) for standalone material region masks (default: texture scale)")
    parser.add_argument("--shader-preset", type=Path, default=None,
                        help="optional JSON preset file overriding default shader parameters per material generator")
    parser.add_argument("--textures", nargs="+", default=None,
                        help="optional subset of 16-hex texture hashes to generate")
    parser.add_argument("--make-layers", type=Path, default=DEFAULT_MAKE_LAYERS,
                        help="path to make_layers.py")
    args = parser.parse_args(argv)

    if args.materials_only:
        target = args.materials_out or args.out
        if target is None:
            parser.error("--materials-only requires --materials-out or --out")
        build_materials_bundle(
            args.spec,
            target,
            mask_scale_override=args.mask_scale if args.mask_scale is not None else args.scale,
            textures_filter=args.textures,
            shader_preset_path=args.shader_preset,
        )
        return 0

    if args.out is None:
        parser.error("--out is required unless --materials-only is set")

    build_recipes(
        args.spec,
        args.out,
        scale_override=args.scale,
        textures_filter=args.textures,
        make_layers_script=args.make_layers,
    )
    if args.materials_out is not None:
        build_materials_bundle(
            args.spec,
            args.materials_out,
            mask_scale_override=args.mask_scale if args.mask_scale is not None else args.scale,
            textures_filter=args.textures,
            shader_preset_path=args.shader_preset,
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
