#!/usr/bin/env python3
"""General UV-polygon region mask rasteriser for detail layers and materials.

Reads model-agnostic UV polygon specs and writes flat RGBA masks whose red
channel stores the integer region ID (0..255) expected by rac::skin.

Requires Python 3 with numpy and Pillow. No game pixels are read.
"""
from __future__ import annotations

import argparse
import json
import math
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw


def expand_polyline_uv(
    points: list,
    smooth: bool = False,
    closed: bool = False,
    steps: int = 8,
) -> list[tuple[float, float]]:
    """Expand a UV control polyline/polygon, optionally subdividing with a centripetal Catmull-Rom spline."""
    pts = [(float(p[0]), float(p[1])) for p in points]
    if not smooth or steps <= 1 or len(pts) < 3:
        return pts
    steps = max(2, min(int(steps), 32))

    def _catmull_seg(
        p0: tuple[float, float],
        p1: tuple[float, float],
        p2: tuple[float, float],
        p3: tuple[float, float],
    ) -> list[tuple[float, float]]:
        # Centripetal Catmull-Rom (alpha = 0.5): passes through p1..p2 with zero cusps or overshoot.
        def _dt(a: tuple[float, float], b: tuple[float, float]) -> float:
            d = math.hypot(b[0] - a[0], b[1] - a[1])
            return max(d ** 0.5, 1e-4)

        t0 = 0.0
        t1 = t0 + _dt(p0, p1)
        t2 = t1 + _dt(p1, p2)
        t3 = t2 + _dt(p2, p3)
        out_seg: list[tuple[float, float]] = []
        for k in range(steps):
            t = t1 + (t2 - t1) * (k / float(steps))
            a1x = (t1 - t) / (t1 - t0) * p0[0] + (t - t0) / (t1 - t0) * p1[0]
            a1y = (t1 - t) / (t1 - t0) * p0[1] + (t - t0) / (t1 - t0) * p1[1]
            a2x = (t2 - t) / (t2 - t1) * p1[0] + (t - t1) / (t2 - t1) * p2[0]
            a2y = (t2 - t) / (t2 - t1) * p1[1] + (t - t1) / (t2 - t1) * p2[1]
            a3x = (t3 - t) / (t3 - t2) * p2[0] + (t - t2) / (t3 - t2) * p3[0]
            a3y = (t3 - t) / (t3 - t2) * p2[1] + (t - t2) / (t3 - t2) * p3[1]

            b1x = (t2 - t) / (t2 - t0) * a1x + (t - t0) / (t2 - t0) * a2x
            b1y = (t2 - t) / (t2 - t0) * a1y + (t - t0) / (t2 - t0) * a2y
            b2x = (t3 - t) / (t3 - t1) * a2x + (t - t1) / (t3 - t1) * a3x
            b2y = (t3 - t) / (t3 - t1) * a2y + (t - t1) / (t3 - t1) * a3y

            cx = (t2 - t) / (t2 - t1) * b1x + (t - t1) / (t2 - t1) * b2x
            cy = (t2 - t) / (t2 - t1) * b1y + (t - t1) / (t2 - t1) * b2y
            out_seg.append((cx, cy))
        return out_seg

    n = len(pts)
    out: list[tuple[float, float]] = []
    if closed:
        for i in range(n):
            out.extend(_catmull_seg(pts[(i - 1) % n], pts[i], pts[(i + 1) % n], pts[(i + 2) % n]))
    else:
        for i in range(n - 1):
            p0 = pts[i - 1] if i > 0 else (2.0 * pts[0][0] - pts[1][0], 2.0 * pts[0][1] - pts[1][1])
            p3 = pts[i + 2] if i + 2 < n else (2.0 * pts[-1][0] - pts[-2][0], 2.0 * pts[-1][1] - pts[-2][1])
            out.extend(_catmull_seg(p0, pts[i], pts[i + 1], p3))
        out.append(pts[-1])
    return out


def _expand_ellipse_uv(ellipse: Any, sname: str) -> list[tuple[float, float]]:
    """Expand an ellipse primitive {'center': [u, v], 'radius' or 'radii', optional 'angle_deg', 'steps'}."""
    if not isinstance(ellipse, dict):
        raise ValueError(f"shape '{sname}': 'ellipse' must be an object")
    center = ellipse.get("center")
    if (
        not isinstance(center, (list, tuple))
        or len(center) != 2
        or not all(isinstance(v, (int, float)) and not isinstance(v, bool) and math.isfinite(float(v)) for v in center)
    ):
        raise ValueError(f"shape '{sname}': ellipse 'center' must be [u, v]")
    cx, cy = float(center[0]), float(center[1])
    if "radii" in ellipse:
        radii = ellipse["radii"]
        if (
            not isinstance(radii, (list, tuple))
            or len(radii) != 2
            or not all(isinstance(v, (int, float)) and not isinstance(v, bool) and float(v) > 0.0 for v in radii)
        ):
            raise ValueError(f"shape '{sname}': ellipse 'radii' must be two positive numbers [ru, rv]")
        rx, ry = float(radii[0]), float(radii[1])
    elif "radius" in ellipse:
        r = ellipse["radius"]
        if not isinstance(r, (int, float)) or isinstance(r, bool) or float(r) <= 0.0:
            raise ValueError(f"shape '{sname}': ellipse 'radius' must be a positive number")
        rx = ry = float(r)
    else:
        raise ValueError(f"shape '{sname}': ellipse requires 'radius' or 'radii'")
    angle_deg = ellipse.get("angle_deg", 0.0)
    if not isinstance(angle_deg, (int, float)) or isinstance(angle_deg, bool) or not math.isfinite(float(angle_deg)):
        raise ValueError(f"shape '{sname}': ellipse 'angle_deg' must be a finite number")
    steps = ellipse.get("steps", 32)
    if not isinstance(steps, int) or isinstance(steps, bool) or not 8 <= steps <= 128:
        raise ValueError(f"shape '{sname}': ellipse 'steps' must be an integer 8..128")
    rad = math.radians(float(angle_deg))
    ca, sa = math.cos(rad), math.sin(rad)
    pts: list[tuple[float, float]] = []
    for k in range(steps):
        th = 2.0 * math.pi * k / float(steps)
        lx = rx * math.cos(th)
        ly = ry * math.sin(th)
        pts.append((cx + lx * ca - ly * sa, cy + lx * sa + ly * ca))
    return pts


def _expand_rect_uv(rect: Any, corner_radius: Any, curve_steps: Any, sname: str) -> list[tuple[float, float]]:
    """Expand a rectangle [u0, v0, u1, v1] with optional rounded corners."""
    if (
        not isinstance(rect, (list, tuple))
        or len(rect) != 4
        or not all(isinstance(v, (int, float)) and not isinstance(v, bool) and math.isfinite(float(v)) for v in rect)
    ):
        raise ValueError(f"shape '{sname}': 'rect' must be [u0, v0, u1, v1]")
    u0, v0, u1, v1 = float(rect[0]), float(rect[1]), float(rect[2]), float(rect[3])
    if u1 <= u0 or v1 <= v0:
        raise ValueError(f"shape '{sname}': 'rect' must have u1 > u0 and v1 > v0")
    cr = 0.0 if corner_radius is None else corner_radius
    if not isinstance(cr, (int, float)) or isinstance(cr, bool) or float(cr) < 0.0:
        raise ValueError(f"shape '{sname}': 'corner_radius' must be >= 0")
    cr_f = min(float(cr), 0.5 * (u1 - u0), 0.5 * (v1 - v0))
    if cr_f <= 1e-6:
        return [(u0, v0), (u1, v0), (u1, v1), (u0, v1)]
    steps = 6 if curve_steps is None else curve_steps
    if not isinstance(steps, int) or isinstance(steps, bool) or not 1 <= steps <= 32:
        raise ValueError(f"shape '{sname}': 'curve_steps' must be an integer 1..32")
    corners = [
        (u1 - cr_f, v0 + cr_f, -0.5 * math.pi, 0.0),
        (u1 - cr_f, v1 - cr_f, 0.0, 0.5 * math.pi),
        (u0 + cr_f, v1 - cr_f, 0.5 * math.pi, math.pi),
        (u0 + cr_f, v0 + cr_f, math.pi, 1.5 * math.pi),
    ]
    pts: list[tuple[float, float]] = []
    for cx, cy, a0, a1 in corners:
        for k in range(steps + 1):
            a = a0 + (a1 - a0) * (k / float(steps))
            pts.append((cx + cr_f * math.cos(a), cy + cr_f * math.sin(a)))
    return pts


def expand_shape_polygon(shape: dict) -> list[tuple[float, float]]:
    """Validate and expand a shape ('polygon', 'ellipse', or 'rect') to UV vertices."""
    sname = shape.get("name", "shape")
    kinds = [k for k in ("polygon", "ellipse", "rect") if k in shape]
    if len(kinds) != 1:
        if not kinds:
            raise ValueError(f"shape '{sname}' needs 'polygon', 'ellipse', or 'rect'")
        raise ValueError(f"shape '{sname}' must specify only one of polygon/ellipse/rect (got {', '.join(kinds)})")

    if "ellipse" in shape:
        return _expand_ellipse_uv(shape["ellipse"], sname)

    if "rect" in shape:
        return _expand_rect_uv(shape["rect"], shape.get("corner_radius", 0.0), shape.get("curve_steps", 6), sname)

    polygon = shape.get("polygon")
    if not isinstance(polygon, list) or len(polygon) < 3:
        raise ValueError(f"shape '{sname}' polygon needs at least 3 [u, v] vertices")
    for pt in polygon:
        if not isinstance(pt, (list, tuple)) or len(pt) != 2:
            raise ValueError(f"shape '{sname}' has invalid polygon vertex {pt!r}")
    smooth = shape.get("smooth", False)
    if not isinstance(smooth, bool):
        raise ValueError(f"shape '{sname}': 'smooth' must be a boolean")
    steps = shape.get("curve_steps", 8)
    if not isinstance(steps, int) or isinstance(steps, bool) or not 1 <= steps <= 32:
        raise ValueError(f"shape '{sname}': 'curve_steps' must be an integer 1..32")
    return expand_polyline_uv(polygon, smooth=smooth, closed=True, steps=steps)


def _dilate_into_background(mask: np.ndarray, radius_px: int) -> np.ndarray:
    """Pad non-zero regions into background (0) by up to radius_px pixels.

    Existing non-zero regions are never overwritten, giving clean mipmap
    margins around UV islands without bleeding across material boundaries.
    """
    if radius_px <= 0:
        return mask
    out = mask.copy()
    shifts = [(-1, 0), (1, 0), (0, -1), (0, 1), (-1, -1), (-1, 1), (1, -1), (1, 1)]
    for _ in range(radius_px):
        zero = out == 0
        if not np.any(zero):
            break
        fill = np.zeros_like(out)
        for dy, dx in shifts:
            shifted = np.zeros_like(out)
            ys = slice(max(0, dy), out.shape[0] + min(0, dy))
            xs = slice(max(0, dx), out.shape[1] + min(0, dx))
            yt = slice(max(0, -dy), out.shape[0] + min(0, -dy))
            xt = slice(max(0, -dx), out.shape[1] + min(0, -dx))
            shifted[yt, xt] = out[ys, xs]
            take = (fill == 0) & (shifted != 0)
            fill[take] = shifted[take]
        out[zero] = fill[zero]
    return out


def interior_distance_px(binary_mask: np.ndarray, max_dist: int) -> np.ndarray:
    """Compute approximate Euclidean interior distance (0..max_dist) from False pixels.

    Fast iterative 3x3 chamfer distance bounded by max_dist; used to feather
    procedural layers smoothly near polygon/region edges so strokes never end
    in a hard step line.
    """
    if max_dist <= 0 or not np.any(binary_mask):
        return np.where(binary_mask, float(max_dist), 0.0).astype(np.float32)

    # Exact Euclidean distance transform via squared-distance propagation up to max_dist.
    # For small max_dist (<= 32 px), iterative 8-neighbor chamfer (1.0 / 1.414) is accurate
    # to < 0.3 px and takes milliseconds in vectorized numpy.
    h, w = binary_mask.shape
    dist = np.where(binary_mask, float(max_dist), 0.0).astype(np.float32)
    # Treat outside image bounds as foreground if mask touches image edge, else background.
    # Actually treating out-of-bounds as foreground avoids artificial fade on tiling edges.
    for _ in range(max_dist):
        p = np.pad(dist, 1, mode="edge")
        cand = np.minimum(
            dist,
            np.minimum(
                np.minimum(p[:-2, 1:-1], p[2:, 1:-1]) + 1.0,
                np.minimum(p[1:-1, :-2], p[1:-1, 2:]) + 1.0,
            ),
        )
        diag = np.minimum(
            np.minimum(p[:-2, :-2], p[:-2, 2:]),
            np.minimum(p[2:, :-2], p[2:, 2:]),
        ) + 1.4142135
        nxt = np.minimum(cand, diag)
        nxt = np.where(binary_mask, np.minimum(nxt, float(max_dist)), 0.0)
        if np.array_equal(nxt, dist):
            break
        dist = nxt
    return dist


def resolve_region_table(tex_entry: dict) -> tuple[dict[int, dict], dict[str, int]]:
    """Validate and index a texture entry's region list.

    Returns (by_id, name_to_id). Region 0 ('none') is always reserved.
    """
    regions = tex_entry.get("regions")
    if not isinstance(regions, list) or not regions:
        raise ValueError("texture entry must declare a non-empty 'regions' list")

    by_id: dict[int, dict] = {0: {"id": 0, "name": "none", "material": "none", "params": {}, "shader": {}}}
    name_to_id: dict[str, int] = {"none": 0}

    for entry in regions:
        if not isinstance(entry, dict):
            raise ValueError("each region entry must be an object")
        rid = entry.get("id")
        name = entry.get("name")
        mat = entry.get("material")
        if not isinstance(rid, int) or isinstance(rid, bool) or not 1 <= rid <= 255:
            raise ValueError(f"region id must be an integer 1..255, got {rid!r}")
        if not isinstance(name, str) or not name.strip():
            raise ValueError(f"region {rid} must have a non-empty string 'name'")
        if not isinstance(mat, str) or not mat.strip():
            raise ValueError(f"region '{name}' must specify a 'material' name")
        if rid in by_id:
            raise ValueError(f"duplicate region id {rid}")
        if name in name_to_id:
            raise ValueError(f"duplicate region name '{name}'")
        params = entry.get("params", {})
        if not isinstance(params, dict):
            raise ValueError(f"region '{name}' params must be an object")
        shader = entry.get("shader", {})
        if not isinstance(shader, dict):
            raise ValueError(f"region '{name}' shader must be an object")
        by_id[rid] = {"id": rid, "name": name, "material": mat, "params": params, "shader": shader}
        name_to_id[name] = rid

    return by_id, name_to_id


def resolve_region_ref(ref: str | int, by_id: dict[int, dict], name_to_id: dict[str, int]) -> int:
    """Resolve a region reference (name or integer ID) against the texture's region table."""
    if isinstance(ref, bool):
        raise ValueError(f"invalid region reference: {ref!r}")
    if isinstance(ref, int):
        if ref not in by_id:
            raise ValueError(f"unknown region id {ref} (declared: {sorted(by_id)})")
        return ref
    if isinstance(ref, str):
        if ref not in name_to_id:
            raise ValueError(f"unknown region name '{ref}' (declared: {sorted(name_to_id)})")
        return name_to_id[ref]
    raise ValueError(f"region reference must be a name or integer id, got {ref!r}")


def rasterise_texture(
    tex_entry: dict,
    scale: int | None = None,
) -> tuple[np.ndarray, np.ndarray, np.ndarray, dict[int, dict], dict[str, int]]:
    """Rasterise a texture entry's UV shapes.

    Returns:
      region_map: uint8 (H, W) with padded region IDs (0..255) for rac::skin mask PNG.
      unpadded_region_map: uint8 (H, W) exact polygon rasterisation before background pad.
      shape_map: int16 (H, W) padded shape index (-1 for background).
      by_id, name_to_id: validated region tables.
    """
    base_size = tex_entry.get("base_size")
    if (
        not isinstance(base_size, list)
        or len(base_size) != 2
        or not all(isinstance(x, int) and not isinstance(x, bool) and x > 0 for x in base_size)
    ):
        raise ValueError(f"base_size must be [width, height] positive integers, got {base_size!r}")

    sc = int(scale if scale is not None else tex_entry.get("scale", 4))
    if not 1 <= sc <= 8:
        raise ValueError(f"scale must be 1..8, got {sc}")

    width, height = base_size[0] * sc, base_size[1] * sc
    by_id, name_to_id = resolve_region_table(tex_entry)

    shapes = tex_entry.get("shapes")
    if not isinstance(shapes, list) or not shapes:
        raise ValueError("texture entry must declare a non-empty 'shapes' list")

    reg_img = Image.new("L", (width, height), 0)
    reg_draw = ImageDraw.Draw(reg_img)
    shape_map = np.full((height, width), -1, dtype=np.int16)

    for idx, shape in enumerate(shapes):
        if not isinstance(shape, dict):
            raise ValueError(f"shape #{idx} must be an object")
        sname = shape.get("name", f"shape_{idx}")
        if "region" not in shape:
            raise ValueError(f"shape '{sname}' missing 'region'")
        rid = resolve_region_ref(shape["region"], by_id, name_to_id)
        poly_uv = expand_shape_polygon(shape)
        poly_px = [(u * width, v * height) for u, v in poly_uv]
        reg_draw.polygon(poly_px, fill=rid)
        tmp = Image.new("L", (width, height), 0)
        ImageDraw.Draw(tmp).polygon(poly_px, fill=255)
        shape_map[np.asarray(tmp) > 0] = idx

    unpadded_region_map = np.asarray(reg_img, dtype=np.uint8)
    pad_uv = float(tex_entry.get("pad_uv", 0.0))
    if pad_uv < 0.0:
        raise ValueError(f"pad_uv must be >= 0, got {pad_uv}")
    pad_px = max(0, int(round(pad_uv * min(width, height))))
    if pad_px > 0:
        region_map = _dilate_into_background(unpadded_region_map, pad_px)
        padded_idx = _dilate_into_background((shape_map + 1).astype(np.uint16), pad_px)
        shape_map = padded_idx.astype(np.int16) - 1
    else:
        region_map = unpadded_region_map.copy()

    return region_map, unpadded_region_map, shape_map, by_id, name_to_id


def mask_to_rgba(region_map: np.ndarray) -> Image.Image:
    """Convert uint8 (H, W) region map to flat RGBA PNG (R=G=B=region_id, A=255)."""
    h, w = region_map.shape
    rgba = np.empty((h, w, 4), dtype=np.uint8)
    rgba[..., 0] = region_map
    rgba[..., 1] = region_map
    rgba[..., 2] = region_map
    rgba[..., 3] = 255
    return Image.fromarray(rgba, mode="RGBA")


def build_aux_rg(
    region_map: np.ndarray,
    height_delta: np.ndarray | None = None,
    border_radius_px: int = 2,
) -> Image.Image:
    """Build the compact 2-channel LA auxiliary map packed alongside a region mask
    (uploaded as RG8 on the GPU, halving VRAM with full height and border sharpness):
      L (R on GPU) = signed height (128 = flat, < 128 recessed, > 128 raised)
      A (G on GPU) = region-interior flag (255 deep inside a region, 0 within
                     border_radius_px of a boundary between different region IDs)
    """
    h, w = region_map.shape
    la = np.empty((h, w, 2), dtype=np.uint8)

    if height_delta is None:
        la[..., 0] = 128
    else:
        la[..., 0] = np.clip(np.rint(128.0 + height_delta * 120.0), 0, 255).astype(np.uint8)

    if border_radius_px <= 0:
        la[..., 1] = 255
    else:
        near_border = np.zeros((h, w), dtype=bool)
        padded = np.pad(region_map, border_radius_px, mode="edge")
        for dy in range(-border_radius_px, border_radius_px + 1):
            for dx in range(-border_radius_px, border_radius_px + 1):
                if dx == 0 and dy == 0:
                    continue
                if dx * dx + dy * dy > border_radius_px * border_radius_px + 1:
                    continue
                ys = border_radius_px + dy
                xs = border_radius_px + dx
                nbr = padded[ys:ys + h, xs:xs + w]
                near_border |= (nbr != region_map)
        la[..., 1] = np.where(near_border, 0, 255).astype(np.uint8)

    return Image.fromarray(la, mode="LA")


def build_aux_rgba(
    region_map: np.ndarray,
    shape_map: np.ndarray,
    shape_flows_deg: list[float],
    height_delta: np.ndarray | None = None,
    border_radius_px: int = 2,
) -> Image.Image:
    """Build the RGBA8 auxiliary map packed alongside a region mask:
      R = signed height (128 = flat, < 128 recessed, > 128 raised)
      G = anisotropic flow cos(angle) mapped [-1, 1] -> [0, 255]
      B = anisotropic flow sin(angle) mapped [-1, 1] -> [0, 255]
      A = region-interior flag (255 deep inside a region, < 255 within
          border_radius_px of a boundary between different region IDs)
    """
    h, w = region_map.shape
    rgba = np.empty((h, w, 4), dtype=np.uint8)

    if height_delta is None:
        rgba[..., 0] = 128
    else:
        rgba[..., 0] = np.clip(np.rint(128.0 + height_delta * 120.0), 0, 255).astype(np.uint8)

    # Encode per-shape flow direction (default 0 deg -> cos=1, sin=0 -> 255, 128).
    gx = np.full((h, w), 255, dtype=np.uint8)
    gy = np.full((h, w), 128, dtype=np.uint8)
    for idx, deg in enumerate(shape_flows_deg):
        rad = math.radians(float(deg))
        cv = int(np.clip(round((0.5 + 0.5 * math.cos(rad)) * 255.0), 0, 255))
        sv = int(np.clip(round((0.5 + 0.5 * math.sin(rad)) * 255.0), 0, 255))
        m = shape_map == idx
        if np.any(m):
            gx[m] = cv
            gy[m] = sv
    rgba[..., 1] = gx
    rgba[..., 2] = gy

    # Mark pixels within border_radius_px of any boundary between two different region IDs.
    if border_radius_px <= 0:
        rgba[..., 3] = 255
    else:
        near_border = np.zeros((h, w), dtype=bool)
        padded = np.pad(region_map, border_radius_px, mode="edge")
        for dy in range(-border_radius_px, border_radius_px + 1):
            for dx in range(-border_radius_px, border_radius_px + 1):
                if dx == 0 and dy == 0:
                    continue
                if dx * dx + dy * dy > border_radius_px * border_radius_px + 1:
                    continue
                ys = border_radius_px + dy
                xs = border_radius_px + dx
                nbr = padded[ys:ys + h, xs:xs + w]
                near_border |= (nbr != region_map)
        rgba[..., 3] = np.where(near_border, 0, 255).astype(np.uint8)

    return Image.fromarray(rgba, mode="RGBA")


def validate_mask(region_map: np.ndarray, valid_ids: set[int]) -> None:
    present = {int(v) for v in np.unique(region_map)}
    unknown = present - valid_ids
    if unknown:
        raise ValueError(f"mask contains undeclared region IDs: {sorted(unknown)}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--spec", type=Path, required=True, help="path to detail-layers JSON data file")
    parser.add_argument("--out", type=Path, required=True, help="output directory for mask PNGs")
    parser.add_argument("--scale", type=int, default=None, help="override scale (1..8)")
    args = parser.parse_args(argv)

    spec = json.loads(args.spec.read_text(encoding="utf-8"))
    args.out.mkdir(parents=True, exist_ok=True)
    for tex_hash, tex_entry in spec.get("textures", {}).items():
        rmap, _, _, by_id, _ = rasterise_texture(tex_entry, scale=args.scale)
        validate_mask(rmap, set(by_id.keys()))
        label = tex_entry.get("label", tex_hash)
        mask_to_rgba(rmap).save(args.out / f"{label}_mask.png", compress_level=6)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
