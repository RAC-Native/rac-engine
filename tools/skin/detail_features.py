#!/usr/bin/env python3
"""General vector drawn-feature rasteriser for detail layers and height maps.

Rasterises hand-authored UV vector features (panel seams, bezels, rivets,
bolts, screws, louvered vents, stitching, creases, folds) at output resolution
using analytic signed distance fields. Produces:
  1. A signed height field in [-1, 1] (0 on plain surfaces) packed into the
     region auxiliary map so edges catch real light in the renderer.
  2. Thin, subtle recess/rim shading overlays that leave plain areas completely
     transparent and untouched.

Contains no game names, model names, hashes, or game pixels.
Requires Python 3 with numpy and Pillow.
"""
from __future__ import annotations

import math
from typing import Any

import numpy as np
from PIL import Image

from detail_mask import expand_polyline_uv, resolve_region_ref

VALID_KINDS = frozenset({
    "seam",
    "groove",
    "crease",
    "panel_edge",
    "bezel",
    "strap_edge",
    "rivet",
    "bolt",
    "screw",
    "louver",
    "vent",
    "stitch",
    "fold",
})


def _smoothstep(edge0: float, edge1: float, x: np.ndarray) -> np.ndarray:
    span = max(edge1 - edge0, 1e-6)
    t = np.clip((x - edge0) / span, 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def _finite_float(val: Any, name: str, lo: float | None = None, hi: float | None = None) -> float:
    if not isinstance(val, (int, float)) or isinstance(val, bool) or not math.isfinite(float(val)):
        raise ValueError(f"feature parameter '{name}' must be a finite number, got {val!r}")
    fv = float(val)
    if (lo is not None and fv < lo) or (hi is not None and fv > hi):
        raise ValueError(f"feature parameter '{name}'={fv} outside [{lo}, {hi}]")
    return fv


def _bbox_slices(
    x0: float, y0: float, x1: float, y1: float, pad: float, w: int, h: int
) -> tuple[slice, slice, np.ndarray, np.ndarray] | None:
    ix0 = max(0, int(math.floor(x0 - pad)))
    iy0 = max(0, int(math.floor(y0 - pad)))
    ix1 = min(w, int(math.ceil(x1 + pad)) + 1)
    iy1 = min(h, int(math.ceil(y1 + pad)) + 1)
    if ix1 <= ix0 or iy1 <= iy0:
        return None
    xs = np.arange(ix0, ix1, dtype=np.float32) + 0.5
    ys = np.arange(iy0, iy1, dtype=np.float32) + 0.5
    gx, gy = np.meshgrid(xs, ys)
    return slice(iy0, iy1), slice(ix0, ix1), gx, gy


def _dist_to_polyline(
    gx: np.ndarray,
    gy: np.ndarray,
    pts_px: list[tuple[float, float]],
    closed: bool = False,
) -> tuple[np.ndarray, np.ndarray]:
    """Unsigned distance and signed side (+1/-1) to a polyline."""
    n = len(pts_px)
    segs = n if closed else n - 1
    best_d2 = np.full(gx.shape, 1e18, dtype=np.float32)
    best_side = np.ones(gx.shape, dtype=np.float32)

    for i in range(segs):
        ax, ay = pts_px[i]
        bx, by = pts_px[(i + 1) % n]
        abx, aby = bx - ax, by - ay
        ab2 = abx * abx + aby * aby
        if ab2 < 1e-8:
            continue
        apx = gx - ax
        apy = gy - ay
        t = np.clip((apx * abx + apy * aby) / ab2, 0.0, 1.0)
        cx = ax + t * abx
        cy = ay + t * aby
        dx = gx - cx
        dy = gy - cy
        d2 = dx * dx + dy * dy
        closer = d2 < best_d2
        if np.any(closer):
            cross = abx * apy - aby * apx
            side = np.where(cross >= 0.0, 1.0, -1.0).astype(np.float32)
            best_side = np.where(closer, side, best_side)
            best_d2 = np.where(closer, d2, best_d2)

    return np.sqrt(best_d2), best_side


def _point_in_polygon(gx: np.ndarray, gy: np.ndarray, pts_px: list[tuple[float, float]]) -> np.ndarray:
    """Vectorised even-odd winding test for a closed polygon."""
    inside = np.zeros(gx.shape, dtype=bool)
    n = len(pts_px)
    j = n - 1
    for i in range(n):
        xi, yi = pts_px[i]
        xj, yj = pts_px[j]
        cond = ((yi > gy) != (yj > gy)) & (gx < (xj - xi) * (gy - yi) / ((yj - yi) + 1e-12) + xi)
        inside ^= cond
        j = i
    return inside


def _dist_to_rounded_rect(
    gx: np.ndarray,
    gy: np.ndarray,
    cx: float,
    cy: float,
    hx: float,
    hy: float,
    r: float,
) -> np.ndarray:
    """Signed distance to an axis-aligned rounded rectangle (< 0 inside)."""
    rr = min(max(r, 0.0), min(hx, hy))
    qx = np.abs(gx - cx) - (hx - rr)
    qy = np.abs(gy - cy) - (hy - rr)
    out_d = np.hypot(np.maximum(qx, 0.0), np.maximum(qy, 0.0))
    in_d = np.minimum(np.maximum(qx, qy), 0.0)
    return out_d + in_d - rr


def _dist_to_regular_polygon(
    gx: np.ndarray,
    gy: np.ndarray,
    cx: float,
    cy: float,
    radius: float,
    sides: int,
    angle_deg: float = 0.0,
) -> np.ndarray:
    """Signed distance to a regular N-gon (< 0 inside)."""
    rad = math.radians(angle_deg)
    ca, sa = math.cos(rad), math.sin(rad)
    dx = gx - cx
    dy = gy - cy
    px = dx * ca + dy * sa
    py = -dx * sa + dy * ca

    # Maximum projection onto the N outward edge normals (exact for convex regular N-gon
    # with tiny smooth rounding at corners via edge distance).
    apothem = radius * math.cos(math.pi / sides)
    sd = np.full(gx.shape, -1e9, dtype=np.float32)
    for k in range(sides):
        th = 2.0 * math.pi * k / sides
        nx, ny = math.cos(th), math.sin(th)
        sd = np.maximum(sd, px * nx + py * ny - apothem)
    return sd


def _accumulate(
    h_buf: np.ndarray,
    dark_buf: np.ndarray,
    hi_buf: np.ndarray,
    sy: slice,
    sx: slice,
    delta_h: np.ndarray,
    dark_a: np.ndarray,
    hi_a: np.ndarray,
    clip_mask: np.ndarray | None,
) -> None:
    if clip_mask is not None:
        m = clip_mask[sy, sx]
        if not np.any(m):
            return
        delta_h = np.where(m, delta_h, 0.0)
        dark_a = np.where(m, dark_a, 0.0)
        hi_a = np.where(m, hi_a, 0.0)

    # Blend signed height by taking the larger-magnitude feature at overlaps
    # while allowing soft addition when features have opposite signs (e.g. screw slot in dome).
    cur = h_buf[sy, sx]
    same_sign = (cur * delta_h) >= 0.0
    stronger = np.where(np.abs(delta_h) > np.abs(cur), delta_h, cur)
    h_buf[sy, sx] = np.clip(np.where(same_sign, stronger, cur + delta_h), -1.0, 1.0)
    dark_buf[sy, sx] = np.maximum(dark_buf[sy, sx], np.clip(dark_a, 0.0, 1.0))
    hi_buf[sy, sx] = np.maximum(hi_buf[sy, sx], np.clip(hi_a, 0.0, 1.0))


def _resolve_positions(feat: dict, w: int, h: int, ctx: str) -> list[tuple[float, float]]:
    positions: list[tuple[float, float]] = []
    if "pos" in feat:
        p = feat["pos"]
        if not isinstance(p, (list, tuple)) or len(p) != 2:
            raise ValueError(f"{ctx}: 'pos' must be [u, v]")
        positions.append((float(p[0]) * w, float(p[1]) * h))
    if "positions" in feat:
        raw = feat["positions"]
        if not isinstance(raw, list) or not raw:
            raise ValueError(f"{ctx}: 'positions' must be a non-empty list of [u, v]")
        for p in raw:
            if not isinstance(p, (list, tuple)) or len(p) != 2:
                raise ValueError(f"{ctx}: invalid position {p!r}")
            positions.append((float(p[0]) * w, float(p[1]) * h))
    if "line" in feat:
        ln = feat["line"]
        if not isinstance(ln, dict) or "start" not in ln or "end" not in ln or "count" not in ln:
            raise ValueError(f"{ctx}: 'line' requires start, end, count")
        cnt = int(ln["count"])
        if cnt < 2 or cnt > 128:
            raise ValueError(f"{ctx}: line count must be 2..128")
        u0, v0 = float(ln["start"][0]), float(ln["start"][1])
        u1, v1 = float(ln["end"][0]), float(ln["end"][1])
        for k in range(cnt):
            t = k / float(cnt - 1)
            positions.append(((u0 + (u1 - u0) * t) * w, (v0 + (v1 - v0) * t) * h))
    if "ring" in feat:
        rg = feat["ring"]
        if not isinstance(rg, dict) or "center" not in rg or "radius" not in rg or "count" not in rg:
            raise ValueError(f"{ctx}: 'ring' requires center, radius, count")
        cnt = int(rg["count"])
        if cnt < 2 or cnt > 128:
            raise ValueError(f"{ctx}: ring count must be 2..128")
        cu, cv = float(rg["center"][0]), float(rg["center"][1])
        ru = float(rg["radius"][0]) if isinstance(rg["radius"], (list, tuple)) else float(rg["radius"])
        rv = float(rg["radius"][1]) if isinstance(rg["radius"], (list, tuple)) else float(rg["radius"])
        start_deg = float(rg.get("start_deg", 0.0))
        for k in range(cnt):
            th = math.radians(start_deg + 360.0 * k / cnt)
            positions.append(((cu + ru * math.cos(th)) * w, (cv + rv * math.sin(th)) * h))
    if not positions:
        raise ValueError(f"{ctx}: must declare 'pos', 'positions', 'line', or 'ring'")
    return positions


def _rasterise_one_feature(
    feat: dict,
    idx: int,
    w: int,
    h: int,
    h_buf: np.ndarray,
    dark_buf: np.ndarray,
    hi_buf: np.ndarray,
    clip_mask: np.ndarray | None,
) -> None:
    if not isinstance(feat, dict):
        raise ValueError(f"features[{idx}] must be an object")
    kind = feat.get("kind")
    if not isinstance(kind, str) or kind not in VALID_KINDS:
        valid = ", ".join(sorted(VALID_KINDS))
        raise ValueError(f"features[{idx}]: unknown kind {kind!r} (valid: {valid})")
    ctx = f"features[{idx}] ({feat.get('name', kind)})"

    scale_px = float(min(w, h))
    color_op = _finite_float(feat.get("color_opacity", 0.22), "color_opacity", 0.0, 1.0)
    hi_op = _finite_float(feat.get("hi_opacity", color_op * 0.45), "hi_opacity", 0.0, 1.0)

    if kind in ("seam", "groove", "crease"):
        pts_uv = feat.get("points")
        if not isinstance(pts_uv, list) or len(pts_uv) < 2:
            raise ValueError(f"{ctx}: requires 'points' with at least 2 [u, v] coordinates")
        closed = bool(feat.get("closed", False))
        smooth = bool(feat.get("smooth", False))
        curve_steps = int(feat.get("curve_steps", 8))
        pts_exp = expand_polyline_uv(pts_uv, smooth=smooth, closed=closed, steps=curve_steps)
        pts_px = [(u * w, v * h) for u, v in pts_exp]

        width_px = max(0.8, _finite_float(feat.get("width", 0.004), "width", 0.0005, 0.25) * scale_px)
        bevel_uv = feat.get("bevel", None)
        bevel_px = max(0.75, (_finite_float(bevel_uv, "bevel", 0.0002, 0.25) * scale_px) if bevel_uv is not None else width_px * 0.65)
        depth = _finite_float(feat.get("depth", -0.68 if kind != "crease" else -0.48), "depth", -1.0, 1.0)

        xs_all = [p[0] for p in pts_px]
        ys_all = [p[1] for p in pts_px]
        box = _bbox_slices(min(xs_all), min(ys_all), max(xs_all), max(ys_all), width_px + bevel_px + 2.0, w, h)
        if box is None:
            return
        sy, sx, gx, gy = box
        dist, _ = _dist_to_polyline(gx, gy, pts_px, closed=closed)
        half_w = width_px * 0.5
        prof = 1.0 - _smoothstep(max(0.0, half_w - bevel_px * 0.35), half_w + bevel_px, dist)
        delta_h = depth * prof
        if depth < 0.0:
            # Thin core shading strictly in the recessed groove; tiny rim catchlight on outer lip.
            core = 1.0 - _smoothstep(0.0, max(1.0, half_w + bevel_px * 0.3), dist)
            rim = _smoothstep(half_w, half_w + bevel_px * 0.7, dist) * (1.0 - _smoothstep(half_w + bevel_px * 0.7, half_w + bevel_px * 1.5, dist))
            dark_a = core * color_op * abs(depth)
            hi_a = rim * hi_op * abs(depth) * 0.55
        else:
            dark_a = np.zeros_like(prof)
            hi_a = prof * hi_op * abs(depth)
        _accumulate(h_buf, dark_buf, hi_buf, sy, sx, delta_h, dark_a, hi_a, clip_mask)
        return

    if kind == "fold":
        pts_uv = feat.get("points")
        if not isinstance(pts_uv, list) or len(pts_uv) < 2:
            raise ValueError(f"{ctx}: fold requires 'points' with at least 2 [u, v] coordinates")
        closed = bool(feat.get("closed", False))
        smooth = bool(feat.get("smooth", True))
        curve_steps = int(feat.get("curve_steps", 8))
        pts_exp = expand_polyline_uv(pts_uv, smooth=smooth, closed=closed, steps=curve_steps)
        pts_px = [(u * w, v * h) for u, v in pts_exp]

        width_px = max(2.0, _finite_float(feat.get("width", 0.014), "width", 0.001, 0.25) * scale_px)
        depth = _finite_float(feat.get("depth", -0.45), "depth", -1.0, 1.0)
        asym = _finite_float(feat.get("asymmetry", 0.35), "asymmetry", -1.0, 1.0)

        xs_all = [p[0] for p in pts_px]
        ys_all = [p[1] for p in pts_px]
        box = _bbox_slices(min(xs_all), min(ys_all), max(xs_all), max(ys_all), width_px * 1.6 + 2.0, w, h)
        if box is None:
            return
        sy, sx, gx, gy = box
        dist, side = _dist_to_polyline(gx, gy, pts_px, closed=closed)
        # Soft trough at center plus subtle asymmetric raised ridge beside it.
        trough = 1.0 - _smoothstep(0.0, width_px, dist)
        ridge_mask = _smoothstep(width_px * 0.2, width_px * 0.75, dist) * (1.0 - _smoothstep(width_px * 0.75, width_px * 1.55, dist))
        ridge = ridge_mask * (0.5 + 0.5 * side * asym) * (-depth * 0.45)
        delta_h = depth * trough + ridge
        dark_a = trough * color_op * abs(depth) * (1.0 if depth < 0.0 else 0.0)
        hi_a = np.maximum(ridge, 0.0) * hi_op
        _accumulate(h_buf, dark_buf, hi_buf, sy, sx, delta_h, dark_a, hi_a, clip_mask)
        return

    if kind in ("panel_edge", "bezel", "strap_edge"):
        width_px = max(1.0, _finite_float(feat.get("width", 0.006), "width", 0.0005, 0.25) * scale_px)
        bevel_uv = feat.get("bevel", None)
        bevel_px = max(0.8, (_finite_float(bevel_uv, "bevel", 0.0002, 0.25) * scale_px) if bevel_uv is not None else width_px * 0.55)
        depth = _finite_float(feat.get("depth", 0.65 if kind == "bezel" else 0.45), "depth", -1.0, 1.0)
        inner_depth = _finite_float(feat.get("inner_depth", 0.0), "inner_depth", -1.0, 1.0)
        pad = width_px + bevel_px + 3.0

        if "center" in feat and ("radius" in feat or "radii" in feat):
            cu, cv = float(feat["center"][0]) * w, float(feat["center"][1]) * h
            if "radii" in feat:
                ru, rv = float(feat["radii"][0]) * w, float(feat["radii"][1]) * h
            else:
                r_uv = _finite_float(feat["radius"], "radius", 0.001, 0.5)
                ru, rv = r_uv * w, r_uv * h
            box = _bbox_slices(cu - ru, cv - rv, cu + ru, cv + rv, pad, w, h)
            if box is None:
                return
            sy, sx, gx, gy = box
            nx = (gx - cu) / max(ru, 1e-4)
            ny = (gy - cv) / max(rv, 1e-4)
            el = np.hypot(nx, ny)
            # Approximate pixel signed distance to ellipse boundary (<0 inside).
            sd = (el - 1.0) * math.sqrt(ru * rv)
        elif "rect" in feat:
            rc = feat["rect"]
            if not isinstance(rc, (list, tuple)) or len(rc) != 4:
                raise ValueError(f"{ctx}: 'rect' must be [u0, v0, u1, v1]")
            x0, y0 = float(rc[0]) * w, float(rc[1]) * h
            x1, y1 = float(rc[2]) * w, float(rc[3]) * h
            cr = _finite_float(feat.get("corner_radius", 0.0), "corner_radius", 0.0, 0.25) * scale_px
            box = _bbox_slices(min(x0, x1), min(y0, y1), max(x0, x1), max(y0, y1), pad, w, h)
            if box is None:
                return
            sy, sx, gx, gy = box
            sd = _dist_to_rounded_rect(gx, gy, 0.5 * (x0 + x1), 0.5 * (y0 + y1), 0.5 * abs(x1 - x0), 0.5 * abs(y1 - y0), cr)
        elif "points" in feat:
            pts_uv = feat["points"]
            closed = bool(feat.get("closed", True))
            min_pts = 3 if closed else 2
            if not isinstance(pts_uv, list) or len(pts_uv) < min_pts:
                raise ValueError(f"{ctx}: {'polygon' if closed else 'open'} bezel requires >= {min_pts} 'points'")
            smooth = bool(feat.get("smooth", False))
            curve_steps = int(feat.get("curve_steps", 8))
            pts_exp = expand_polyline_uv(pts_uv, smooth=smooth, closed=closed, steps=curve_steps)
            pts_px = [(u * w, v * h) for u, v in pts_exp]
            xs_all = [p[0] for p in pts_px]
            ys_all = [p[1] for p in pts_px]
            box = _bbox_slices(min(xs_all), min(ys_all), max(xs_all), max(ys_all), pad, w, h)
            if box is None:
                return
            sy, sx, gx, gy = box
            ud, _ = _dist_to_polyline(gx, gy, pts_px, closed=closed)
            if closed:
                inside = _point_in_polygon(gx, gy, pts_px)
                sd = np.where(inside, -ud, ud)
            else:
                sd = ud
        else:
            raise ValueError(f"{ctx}: requires 'center'+'radius'/'radii', 'rect', or 'points'")

        half_w = width_px * 0.5
        rim_prof = 1.0 - _smoothstep(max(0.0, half_w - bevel_px * 0.35), half_w + bevel_px, np.abs(sd))
        delta_h = depth * rim_prof
        # Subtle recessed outer seam groove right outside a raised bezel/strap edge.
        outer_seam = (
            _smoothstep(half_w + bevel_px * 0.1, half_w + bevel_px * 0.65, sd)
            * (1.0 - _smoothstep(half_w + bevel_px * 0.65, half_w + bevel_px * 1.45, sd))
        )
        if depth > 0.0:
            delta_h = delta_h - outer_seam * (abs(depth) * 0.32)
        if abs(inner_depth) > 1e-4:
            in_prof = 1.0 - _smoothstep(-half_w - bevel_px, -half_w, sd)
            delta_h = np.where(np.abs(in_prof * inner_depth) > np.abs(delta_h), in_prof * inner_depth, delta_h)

        dark_a = (outer_seam * color_op * abs(depth) * 0.85) if depth > 0.0 else (rim_prof * color_op * abs(depth))
        if inner_depth < 0.0:
            in_edge = _smoothstep(-half_w - bevel_px * 1.5, -half_w - bevel_px * 0.2, sd) * (1.0 - _smoothstep(-half_w, 0.0, sd))
            dark_a = np.maximum(dark_a, in_edge * color_op * abs(inner_depth) * 0.7)
        hi_a = rim_prof * hi_op * max(depth, 0.0)
        _accumulate(h_buf, dark_buf, hi_buf, sy, sx, delta_h, dark_a, hi_a, clip_mask)
        return

    if kind in ("rivet", "bolt", "screw"):
        positions = _resolve_positions(feat, w, h, ctx)
        rad_px = max(1.2, _finite_float(feat.get("radius", 0.008), "radius", 0.001, 0.2) * scale_px)
        bevel_uv = feat.get("bevel", None)
        bevel_px = max(0.8, (_finite_float(bevel_uv, "bevel", 0.0002, 0.2) * scale_px) if bevel_uv is not None else rad_px * 0.35)
        depth = _finite_float(feat.get("depth", 0.72), "depth", -1.0, 1.0)
        sides = int(feat.get("sides", 6 if kind == "bolt" else 0))
        angle_deg = _finite_float(feat.get("angle_deg", feat.get("slot_deg", 35.0)), "angle_deg", -360.0, 360.0)
        slot_width_ratio = _finite_float(feat.get("slot_width", 0.24), "slot_width", 0.05, 0.6)
        cross_slot = bool(feat.get("cross", False))
        collar_w = max(0.9, rad_px * 0.24)
        pad = rad_px + bevel_px + collar_w + 3.0

        for cx, cy in positions:
            box = _bbox_slices(cx - rad_px, cy - rad_px, cx + rad_px, cy + rad_px, pad, w, h)
            if box is None:
                continue
            sy, sx, gx, gy = box
            dx = gx - cx
            dy = gy - cy
            dist = np.hypot(dx, dy)

            if kind == "bolt" and sides >= 3:
                sd = _dist_to_regular_polygon(gx, gy, cx, cy, rad_px, sides, angle_deg)
                head = 1.0 - _smoothstep(-bevel_px, bevel_px * 0.4, sd)
                collar = _smoothstep(-0.2, collar_w * 0.55, sd) * (1.0 - _smoothstep(collar_w * 0.55, collar_w * 1.4, sd))
            else:
                # Smooth spherical dome for rivet or countersunk/domed screw head.
                u_r = np.clip(dist / max(rad_px, 1e-4), 0.0, 1.5)
                dome = np.sqrt(np.clip(1.0 - u_r * u_r, 0.0, 1.0))
                edge_aa = 1.0 - _smoothstep(rad_px - bevel_px * 0.35, rad_px + bevel_px * 0.5, dist)
                head = np.where(u_r < 1.0, 0.35 + 0.65 * dome, 0.0) * edge_aa
                collar = _smoothstep(rad_px - 0.3, rad_px + collar_w * 0.6, dist) * (1.0 - _smoothstep(rad_px + collar_w * 0.6, rad_px + collar_w * 1.6, dist))

            delta_h = depth * head - collar * (abs(depth) * 0.30)
            dark_a = collar * color_op * abs(depth) * 0.85
            hi_a = head * hi_op * max(depth, 0.0) * 0.75

            if kind == "screw":
                rad_a = math.radians(angle_deg)
                ca, sa = math.cos(rad_a), math.sin(rad_a)
                sl_along = dx * ca + dy * sa
                sl_across = -dx * sa + dy * ca
                sw = max(0.8, rad_px * slot_width_ratio)
                s_len = rad_px * 0.76
                slot_d = np.maximum(np.abs(sl_across) - sw * 0.5, np.abs(sl_along) - s_len)
                if cross_slot:
                    slot_d2 = np.maximum(np.abs(sl_along) - sw * 0.5, np.abs(sl_across) - s_len)
                    slot_d = np.minimum(slot_d, slot_d2)
                slot_m = 1.0 - _smoothstep(-0.4, max(0.9, bevel_px * 0.45), slot_d)
                delta_h = delta_h * (1.0 - slot_m) - slot_m * (abs(depth) * 0.75)
                dark_a = np.maximum(dark_a, slot_m * color_op * 1.15)
                hi_a = hi_a * (1.0 - slot_m)

            _accumulate(h_buf, dark_buf, hi_buf, sy, sx, delta_h, dark_a, hi_a, clip_mask)
        return

    if kind in ("louver", "vent"):
        rc = feat.get("rect")
        if not isinstance(rc, (list, tuple)) or len(rc) != 4:
            raise ValueError(f"{ctx}: louver/vent requires 'rect': [u0, v0, u1, v1]")
        x0, y0 = float(rc[0]) * w, float(rc[1]) * h
        x1, y1 = float(rc[2]) * w, float(rc[3]) * h
        if x1 < x0:
            x0, x1 = x1, x0
        if y1 < y0:
            y0, y1 = y1, y0
        slats = int(feat.get("slats", 4))
        if not 1 <= slats <= 32:
            raise ValueError(f"{ctx}: slats must be 1..32")
        orient = str(feat.get("orientation", "horizontal"))
        if orient not in ("horizontal", "vertical"):
            raise ValueError(f"{ctx}: orientation must be 'horizontal' or 'vertical'")
        slat_ratio = _finite_float(feat.get("slat_ratio", 0.44), "slat_ratio", 0.15, 0.85)
        frame_px = _finite_float(feat.get("frame_width", 0.005), "frame_width", 0.0, 0.15) * scale_px
        depth = _finite_float(feat.get("depth", -0.82), "depth", -1.0, 1.0)
        bevel_uv = feat.get("bevel", None)
        bevel_px = max(0.8, (_finite_float(bevel_uv, "bevel", 0.0002, 0.15) * scale_px) if bevel_uv is not None else max(1.2, frame_px * 0.5))
        cr = _finite_float(feat.get("corner_radius", 0.004), "corner_radius", 0.0, 0.2) * scale_px

        pad = frame_px + bevel_px + 3.0
        box = _bbox_slices(x0, y0, x1, y1, pad, w, h)
        if box is None:
            return
        sy, sx, gx, gy = box
        cx, cy = 0.5 * (x0 + x1), 0.5 * (y0 + y1)
        hx, hy = 0.5 * (x1 - x0), 0.5 * (y1 - y0)

        delta_h = np.zeros_like(gx)
        dark_a = np.zeros_like(gx)
        hi_a = np.zeros_like(gx)

        # Optional raised outer frame bezel around the vent opening.
        if frame_px > 0.0:
            sd_frame = _dist_to_rounded_rect(gx, gy, cx, cy, hx, hy, cr)
            hw = frame_px * 0.5
            rim = 1.0 - _smoothstep(max(0.0, hw - bevel_px * 0.3), hw + bevel_px, np.abs(sd_frame))
            outer = _smoothstep(hw, hw + bevel_px * 0.8, sd_frame) * (1.0 - _smoothstep(hw + bevel_px * 0.8, hw + bevel_px * 1.6, sd_frame))
            delta_h = rim * (abs(depth) * 0.55) - outer * (abs(depth) * 0.25)
            dark_a = outer * color_op * 0.65
            hi_a = rim * hi_op * 0.70

        # Inner slat slots spaced evenly inside the opening.
        inset = frame_px * 0.75 + 1.0
        ix0, ix1 = x0 + inset, x1 - inset
        iy0, iy1 = y0 + inset, y1 - inset
        if ix1 > ix0 + 2.0 and iy1 > iy0 + 2.0:
            span = (iy1 - iy0) if orient == "horizontal" else (ix1 - ix0)
            pitch = span / float(slats)
            slot_half = 0.5 * pitch * slat_ratio
            for k in range(slats):
                pos = (iy0 if orient == "horizontal" else ix0) + (k + 0.5) * pitch
                if orient == "horizontal":
                    sd_s = _dist_to_rounded_rect(gx, gy, 0.5 * (ix0 + ix1), pos, 0.5 * (ix1 - ix0), slot_half, min(slot_half, 2.0))
                else:
                    sd_s = _dist_to_rounded_rect(gx, gy, pos, 0.5 * (iy0 + iy1), slot_half, 0.5 * (iy1 - iy0), min(slot_half, 2.0))
                slot_m = 1.0 - _smoothstep(-bevel_px * 0.4, bevel_px * 0.8, sd_s)
                # Angled louver lip highlight on the upper edge of each slat.
                lip_off = (gy - (pos + slot_half)) if orient == "horizontal" else (gx - (pos + slot_half))
                lip_m = (1.0 - _smoothstep(0.0, max(1.5, bevel_px * 1.4), np.abs(lip_off))) * (1.0 - _smoothstep(0.0, bevel_px, sd_s - bevel_px))
                delta_h = np.where(slot_m > 0.01, depth * slot_m, delta_h + lip_m * (abs(depth) * 0.22))
                dark_a = np.maximum(dark_a, slot_m * color_op * 1.15)
                hi_a = np.maximum(hi_a, lip_m * hi_op * 0.60 * (1.0 - slot_m))

        _accumulate(h_buf, dark_buf, hi_buf, sy, sx, delta_h, dark_a, hi_a, clip_mask)
        return

    if kind == "stitch":
        pts_uv = feat.get("points")
        if not isinstance(pts_uv, list) or len(pts_uv) < 2:
            raise ValueError(f"{ctx}: stitch requires 'points' with at least 2 [u, v] coordinates")
        closed = bool(feat.get("closed", False))
        smooth = bool(feat.get("smooth", False))
        curve_steps = int(feat.get("curve_steps", 8))
        pts_exp = expand_polyline_uv(pts_uv, smooth=smooth, closed=closed, steps=curve_steps)
        pts_px = [(u * w, v * h) for u, v in pts_exp]

        pitch_px = max(3.5, _finite_float(feat.get("pitch", 0.012), "pitch", 0.002, 0.25) * scale_px)
        dash_px = max(1.5, _finite_float(feat.get("dash", 0.006), "dash", 0.001, 0.2) * scale_px)
        width_px = max(0.9, _finite_float(feat.get("width", 0.0026), "width", 0.0005, 0.1) * scale_px)
        bevel_px = max(0.7, width_px * 0.6)
        depth = _finite_float(feat.get("depth", 0.58), "depth", 0.0, 1.0)
        groove_depth = _finite_float(feat.get("groove_depth", -0.28), "groove_depth", -1.0, 0.0)

        arr = np.asarray(pts_px, dtype=np.float32)
        if closed:
            arr = np.vstack([arr, arr[0:1]])
        diffs = np.diff(arr, axis=0)
        seg_lens = np.hypot(diffs[:, 0], diffs[:, 1])
        cum = np.concatenate([[0.0], np.cumsum(seg_lens)])
        total = float(cum[-1])
        if total < 2.0:
            return

        xs_all = arr[:, 0]
        ys_all = arr[:, 1]
        box = _bbox_slices(float(xs_all.min()), float(ys_all.min()), float(xs_all.max()), float(ys_all.max()), width_px * 2.5 + 3.0, w, h)
        if box is None:
            return
        sy, sx, gx, gy = box

        # Faint recessed needle channel along the full stitch path.
        dist_all, _ = _dist_to_polyline(gx, gy, [(float(p[0]), float(p[1])) for p in arr], closed=False)
        ch_w = width_px * 0.75
        groove_m = 1.0 - _smoothstep(0.0, ch_w + bevel_px, dist_all)
        delta_h = groove_depth * groove_m
        dark_a = groove_m * color_op * 0.55
        hi_a = np.zeros_like(groove_m)

        # Individual raised rounded-capsule thread dashes.
        s = pitch_px * 0.35
        n_pts = len(arr)
        half_w = width_px * 0.55
        while s + dash_px * 0.5 < total:
            s0 = s
            s1 = min(s + dash_px, total)
            i0 = min(max(int(np.searchsorted(cum, s0, side="right")) - 1, 0), n_pts - 2)
            t0 = (s0 - cum[i0]) / max(float(seg_lens[i0]), 1e-5)
            p0 = arr[i0] + diffs[i0] * t0

            i1 = min(max(int(np.searchsorted(cum, s1, side="right")) - 1, 0), n_pts - 2)
            t1 = (s1 - cum[i1]) / max(float(seg_lens[i1]), 1e-5)
            p1 = arr[i1] + diffs[i1] * t1

            abx, aby = float(p1[0] - p0[0]), float(p1[1] - p0[1])
            ab2 = abx * abx + aby * aby
            if ab2 > 0.25:
                apx = gx - float(p0[0])
                apy = gy - float(p0[1])
                tt = np.clip((apx * abx + apy * aby) / ab2, 0.0, 1.0)
                dd = np.hypot(gx - (float(p0[0]) + tt * abx), gy - (float(p0[1]) + tt * aby))
                dash_m = 1.0 - _smoothstep(max(0.0, half_w - bevel_px * 0.3), half_w + bevel_px * 0.65, dd)
                # Subtle dark needle holes at ends of each stitch.
                hole_d = np.minimum(np.hypot(gx - float(p0[0]), gy - float(p0[1])), np.hypot(gx - float(p1[0]), gy - float(p1[1])))
                hole_m = (1.0 - _smoothstep(0.0, max(1.0, half_w * 0.9), hole_d)) * (1.0 - dash_m * 0.6)
                delta_h = np.where(dash_m > 0.05, np.maximum(delta_h, depth * dash_m), delta_h)
                dark_a = np.maximum(dark_a, hole_m * color_op * 0.95)
                hi_a = np.maximum(hi_a, dash_m * hi_op * 0.85)
            s += pitch_px

        _accumulate(h_buf, dark_buf, hi_buf, sy, sx, delta_h, dark_a, hi_a, clip_mask)
        return


def rasterise_features(
    tex_entry: dict,
    width: int,
    height: int,
    region_map: np.ndarray,
    by_id: dict[int, dict],
    name_to_id: dict[str, int],
) -> tuple[np.ndarray, Image.Image | None, Image.Image | None]:
    """Rasterise optional texture-level vector 'features'.

    Returns:
      height_delta: float32 (H, W) in [-1, 1] (0 everywhere plain).
      dark_img: optional RGBA multiply image (None if all transparent).
      hi_img: optional RGBA screen image (None if all transparent).
    """
    raw = tex_entry.get("features", [])
    if not isinstance(raw, list):
        raise ValueError("'features' must be a list")

    h_buf = np.zeros((height, width), dtype=np.float32)
    dark_buf = np.zeros((height, width), dtype=np.float32)
    hi_buf = np.zeros((height, width), dtype=np.float32)

    for idx, feat in enumerate(raw):
        clip_mask: np.ndarray | None = None
        if isinstance(feat, dict) and feat.get("region") is not None:
            rid = resolve_region_ref(feat["region"], by_id, name_to_id)
            clip_mask = region_map == rid
        _rasterise_one_feature(feat, idx, width, height, h_buf, dark_buf, hi_buf, clip_mask)

    dark_img: Image.Image | None = None
    hi_img: Image.Image | None = None

    if np.any(dark_buf > 1e-3):
        rgba = np.zeros((height, width, 4), dtype=np.uint8)
        a = np.clip(np.rint(dark_buf * 255.0), 0, 255).astype(np.uint8)
        nz = a > 0
        rgba[nz, 0] = 28
        rgba[nz, 1] = 28
        rgba[nz, 2] = 32
        rgba[nz, 3] = a[nz]
        dark_img = Image.fromarray(rgba, mode="RGBA")

    if np.any(hi_buf > 1e-3):
        rgba = np.zeros((height, width, 4), dtype=np.uint8)
        a = np.clip(np.rint(hi_buf * 255.0), 0, 255).astype(np.uint8)
        nz = a > 0
        rgba[nz, 0] = 242
        rgba[nz, 1] = 245
        rgba[nz, 2] = 250
        rgba[nz, 3] = a[nz]
        hi_img = Image.fromarray(rgba, mode="RGBA")

    return h_buf, dark_img, hi_img
