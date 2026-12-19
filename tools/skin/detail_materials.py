#!/usr/bin/env python3
"""Registered library of procedural material generators for detail layers.

Each generator is registered by name in GENERATORS, declares its parameter
defaults and validation bounds, and synthesises deterministic, band-limited
RGBA detail layers from scratch. No game names, model names, hashes, or
original game pixels appear anywhere here.

Requires Python 3 with numpy and Pillow.
"""
from __future__ import annotations

import hashlib
import math
from dataclasses import dataclass
from typing import Any, Callable

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

from detail_mask import interior_distance_px


@dataclass(frozen=True)
class LayerOutput:
    """One generated RGBA detail layer ready to be written and added to skin.json."""
    suffix: str
    blend: str
    opacity: float
    region_id: int
    image: Image.Image


@dataclass(frozen=True)
class ParamSpec:
    kind: str  # "float", "int", "bool", "rgb"
    default: Any
    lo: float | None = None
    hi: float | None = None


@dataclass(frozen=True)
class MaterialGenerator:
    name: str
    description: str
    params: dict[str, ParamSpec]
    generate: Callable[
        [
            list[dict],        # shapes in this region (with merged params & unpadded mask)
            np.ndarray,        # region_map (H, W) uint8
            np.ndarray,        # unpadded_region_map (H, W) uint8
            int,               # region_id
            str,               # seed_key (e.g. texture hash)
            dict[str, Any],    # merged region-level params
        ],
        list[LayerOutput],
    ]


def seed_from(*parts: str) -> int:
    h = hashlib.blake2b(":".join(parts).encode("utf-8"), digest_size=8).digest()
    return int.from_bytes(h, "little")


def _quintic(t: np.ndarray) -> np.ndarray:
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0)


def _smoothstep(t: np.ndarray) -> np.ndarray:
    c = np.clip(t, 0.0, 1.0)
    return c * c * (3.0 - 2.0 * c)


def _value_noise(
    u: np.ndarray,
    v: np.ndarray,
    period_u: int,
    period_v: int,
    seed: int,
) -> np.ndarray:
    """Periodic 2D quintic-interpolated value noise in [-1, 1]."""
    rng = np.random.default_rng(seed)
    grid = rng.uniform(-1.0, 1.0, size=(period_v, period_u)).astype(np.float32)

    fu = np.mod(u, float(period_u))
    fv = np.mod(v, float(period_v))
    iu0 = np.floor(fu).astype(np.int32) % period_u
    iv0 = np.floor(fv).astype(np.int32) % period_v
    iu1 = (iu0 + 1) % period_u
    iv1 = (iv0 + 1) % period_v

    tu = _quintic(fu - np.floor(fu))
    tv = _quintic(fv - np.floor(fv))

    c00 = grid[iv0, iu0]
    c10 = grid[iv0, iu1]
    c01 = grid[iv1, iu0]
    c11 = grid[iv1, iu1]

    top = c00 + (c10 - c00) * tu
    bot = c01 + (c11 - c01) * tu
    return top + (bot - top) * tv


def _fbm_aniso(
    x: np.ndarray,
    y: np.ndarray,
    angle_deg: float,
    scale_along: float,
    scale_across: float,
    seed: int,
    warp_amp: float = 0.0,
    warp_scale: float = 32.0,
) -> np.ndarray:
    """Anisotropic smooth value noise aligned to angle_deg, with optional gentle domain warp."""
    rad = math.radians(angle_deg)
    ca, sa = math.cos(rad), math.sin(rad)
    along = x * ca + y * sa
    across = -x * sa + y * ca

    if warp_amp > 0.0:
        pu = max(4, int(round(x.shape[1] / max(warp_scale, 1.0))))
        pv = max(4, int(round(x.shape[0] / max(warp_scale, 1.0))))
        w = _value_noise(x / warp_scale, y / warp_scale, pu, pv, seed ^ 0x5A3C)
        across = across + w * warp_amp

    p_along = max(8, int(round(max(x.shape) / max(scale_along, 1.0))) * 2)
    p_across = max(8, int(round(max(x.shape) / max(scale_across, 1.0))) * 2)
    return _value_noise(along / scale_along, across / scale_across, p_along, p_across, seed)


def _voronoi_pebble(
    x: np.ndarray,
    y: np.ndarray,
    cell_px: float,
    seed: int,
    jitter: float = 0.86,
) -> np.ndarray:
    """Isotropic jittered Worley/Voronoi organic pebble field in [0, 1].

    Produces small irregular rounded cells with soft pore valleys and zero
    axis-aligned grid artifacts.
    """
    h, w = x.shape
    cell = max(2.2, float(cell_px))
    nx = max(8, int(round(w / cell)))
    ny = max(8, int(round(h / cell)))
    # Adjust exact cell size to tile cleanly across the canvas.
    sx = w / float(nx)
    sy = h / float(ny)

    rng = np.random.default_rng(seed)
    margin = 0.5 * (1.0 - jitter)
    jx = rng.uniform(margin, 1.0 - margin, size=(ny, nx)).astype(np.float32)
    jy = rng.uniform(margin, 1.0 - margin, size=(ny, nx)).astype(np.float32)

    u = x / sx
    v = y / sy
    iu = np.floor(u).astype(np.int32)
    iv = np.floor(v).astype(np.int32)
    fu = u - iu
    fv = v - iv

    min1 = np.full((h, w), 1e9, dtype=np.float32)
    min2 = np.full((h, w), 1e9, dtype=np.float32)

    for dy in (-1, 0, 1):
        cy = (iv + dy) % ny
        for dx in (-1, 0, 1):
            cx = (iu + dx) % nx
            px = dx + jx[cy, cx] - fu
            py = dy + jy[cy, cx] - fv
            d2 = px * px + py * py
            closer = d2 < min1
            min2 = np.where(closer, min1, np.minimum(min2, d2))
            min1 = np.where(closer, d2, min1)

    d1 = np.sqrt(min1)
    d2 = np.sqrt(min2)
    pore = _smoothstep((d2 - d1) / 0.36)
    dome = 1.0 - _smoothstep(d1 / 0.82)
    return 0.62 * pore + 0.38 * dome


def _normalize_in_mask(field: np.ndarray, active: np.ndarray) -> np.ndarray:
    """Zero-mean, unit-RMS normalisation inside active pixels."""
    if not np.any(active):
        return field
    vals = field[active]
    mean = float(vals.mean())
    std = float(vals.std())
    out = field.copy()
    if std > 1e-5:
        out[active] = (vals - mean) / std
    else:
        out[active] = 0.0
    return out


def _erode_binary(mask: np.ndarray, steps: int) -> np.ndarray:
    cur = mask.copy()
    for step in range(steps):
        if not np.any(cur):
            break
        padded = np.pad(cur, 1, mode="constant", constant_values=False)
        nxt = (
            padded[1:-1, 1:-1]
            & padded[:-2, 1:-1]
            & padded[2:, 1:-1]
            & padded[1:-1, :-2]
            & padded[1:-1, 2:]
        )
        if step % 2 == 1:
            nxt &= padded[:-2, :-2] & padded[:-2, 2:] & padded[2:, :-2] & padded[2:, 2:]
        cur = nxt
    return cur


def _trace_contours(mask: np.ndarray) -> list[list[tuple[int, int]]]:
    padded = np.pad(mask, 1, mode="constant", constant_values=False)
    interior = (
        padded[1:-1, 1:-1]
        & padded[:-2, 1:-1]
        & padded[2:, 1:-1]
        & padded[1:-1, :-2]
        & padded[1:-1, 2:]
    )
    boundary = mask & ~interior
    ys, xs = np.where(boundary)
    if len(ys) == 0:
        return []

    bset = set(zip(xs.tolist(), ys.tolist()))
    visited: set[tuple[int, int]] = set()
    nbrs = [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1)]
    loops: list[list[tuple[int, int]]] = []

    for start in sorted(bset):
        if start in visited:
            continue
        loop = [start]
        visited.add(start)
        cur = start
        prev_dir = 0
        while True:
            found = None
            for k in range(8):
                d = (prev_dir + k) % 8
                cand = (cur[0] + nbrs[d][0], cur[1] + nbrs[d][1])
                if cand in bset and cand not in visited:
                    found = (cand, d)
                    break
            if found is None:
                break
            cur, d = found
            visited.add(cur)
            loop.append(cur)
            prev_dir = (d + 5) % 8
        if len(loop) >= 12:
            loops.append(loop)
    return loops


def _draw_dashed_polyline(
    dark_draw: ImageDraw.ImageDraw,
    hi_draw: ImageDraw.ImageDraw,
    pts: list[tuple[float, float]],
    pitch: float,
    dash: float,
    groove_width: float,
    stitch_width: float,
    closed: bool = False,
    groove_only: bool = False,
) -> None:
    """Draw a recessed seam groove and optional evenly spaced saddle stitches along a polyline."""
    if len(pts) < 2:
        return
    arr = np.asarray(pts, dtype=np.float32)
    if closed:
        arr = np.vstack([arr, arr[0:1]])
    n = len(arr)
    g_pts = [(float(p[0]), float(p[1])) for p in arr]
    dark_draw.line(g_pts, fill=145 if groove_only else 115, width=max(1, int(round(groove_width))))
    if groove_only:
        return

    diffs = np.diff(arr, axis=0)
    seg_lens = np.hypot(diffs[:, 0], diffs[:, 1])
    cum = np.concatenate([[0.0], np.cumsum(seg_lens)])
    total = float(cum[-1])
    if total < pitch * 1.5:
        return

    s = pitch * 0.35
    sw = max(1, int(round(stitch_width)))
    off = max(0.8, sw * 0.7)
    while s + dash < total - pitch * 0.15:
        i0 = min(max(int(np.searchsorted(cum, s, side="right")) - 1, 0), n - 2)
        t0 = (s - cum[i0]) / max(float(seg_lens[i0]), 1e-5)
        p0 = arr[i0] + diffs[i0] * t0

        s1 = s + dash
        i1 = min(max(int(np.searchsorted(cum, s1, side="right")) - 1, 0), n - 2)
        t1 = (s1 - cum[i1]) / max(float(seg_lens[i1]), 1e-5)
        p1 = arr[i1] + diffs[i1] * t1

        dark_draw.line([(float(p0[0]), float(p0[1])), (float(p1[0]), float(p1[1]))], fill=225, width=sw)
        tang = p1 - p0
        tl = float(np.hypot(tang[0], tang[1]))
        if tl > 1e-3:
            nx, ny = -tang[1] / tl, tang[0] / tl
            hi_draw.line(
                [
                    (float(p0[0] + nx * off), float(p0[1] + ny * off)),
                    (float(p1[0] + nx * off), float(p1[1] + ny * off)),
                ],
                fill=210,
                width=max(1, sw),
            )
        s += pitch


def _make_overlay_rgba(
    delta: np.ndarray,
    active: np.ndarray,
    amplitude: float,
    alpha_weight: np.ndarray | None = None,
) -> Image.Image:
    """Pack a zero-mean float field into an RGBA overlay layer (neutral=128, transparent outside active)."""
    h, w = delta.shape
    rgba = np.zeros((h, w, 4), dtype=np.uint8)
    clipped = np.clip(delta * amplitude, -96.0, 96.0)
    vals = np.clip(np.rint(128.0 + clipped), 0, 255).astype(np.uint8)
    if alpha_weight is None:
        a = np.where(active, 255, 0).astype(np.uint8)
    else:
        a = np.where(active, np.clip(np.rint(alpha_weight * 255.0), 0, 255), 0).astype(np.uint8)
    nz = a > 0
    rgba[nz, 0] = vals[nz]
    rgba[nz, 1] = vals[nz]
    rgba[nz, 2] = vals[nz]
    rgba[nz, 3] = a[nz]
    return Image.fromarray(rgba, mode="RGBA")


def _make_tint_alpha_rgba(
    rgb: tuple[int, int, int],
    alpha_f: np.ndarray,
    active: np.ndarray,
) -> Image.Image:
    h, w = alpha_f.shape
    rgba = np.zeros((h, w, 4), dtype=np.uint8)
    a = np.clip(np.rint(alpha_f * 255.0), 0, 255).astype(np.uint8)
    a[~active] = 0
    nz = a > 0
    rgba[nz, 0] = rgb[0]
    rgba[nz, 1] = rgb[1]
    rgba[nz, 2] = rgb[2]
    rgba[nz, 3] = a[nz]
    return Image.fromarray(rgba, mode="RGBA")


def _compute_edge_fade(
    region_mask: np.ndarray,
    unpadded_region_mask: np.ndarray,
    shapes: list[dict],
    default_fade_px: float,
    unit: float,
) -> np.ndarray:
    """Per-pixel alpha feather [0, 1] that fades strokes softly near polygon edges."""
    h, w = region_mask.shape
    alpha = np.where(region_mask, 1.0, 0.0).astype(np.float32)

    # Determine max fade distance needed across the region's shapes.
    max_fade = default_fade_px
    for s in shapes:
        max_fade = max(max_fade, float(s["params"].get("edge_fade_px", default_fade_px)))
    max_fade_i = int(round(max_fade * max(unit, 0.25)))
    if max_fade_i <= 0:
        return alpha

    reg_dist = interior_distance_px(unpadded_region_mask, max_fade_i)
    for s in shapes:
        fade_px = float(s["params"].get("edge_fade_px", default_fade_px)) * max(unit, 0.25)
        if fade_px <= 0.0:
            continue
        smask = s["mask"]
        if not np.any(smask):
            continue
        if s["params"].get("fade_shape_edges", False):
            sdist = interior_distance_px(s.get("unpadded_mask", smask), max(1, int(round(fade_px))))
            w_fade = _smoothstep(sdist / fade_px)
        else:
            w_fade = _smoothstep(reg_dist / fade_px)
        alpha[smask] = w_fade[smask]
    return alpha


def _render_contour_seams(
    shapes: list[dict],
    width: int,
    height: int,
    unit: float,
) -> tuple[np.ndarray, np.ndarray]:
    """Render opt-in contour stitching only for shapes with contour_seams=True."""
    dark_img = Image.new("L", (width, height), 0)
    hi_img = Image.new("L", (width, height), 0)
    dark_draw = ImageDraw.Draw(dark_img)
    hi_draw = ImageDraw.Draw(hi_img)
    any_drawn = False

    for s in shapes:
        p = s["params"]
        if not p.get("contour_seams", False):
            continue
        seam_unit = max(unit, 0.34)
        inset = max(2, int(round(float(p.get("seam_inset_px", 6.5)) * seam_unit)))
        pitch = max(5.0, float(p.get("seam_pitch_px", 12.0)) * seam_unit)
        dash = max(2.2, float(p.get("seam_dash_px", 5.5)) * seam_unit)
        gw = max(1.0, 1.8 * seam_unit)
        sw = max(1.0, 1.7 * seam_unit)

        inset_mask = _erode_binary(s["unpadded_mask"], inset)
        for loop in _trace_contours(inset_mask):
            pts = np.asarray(loop, dtype=np.float32)
            if len(pts) < 16:
                continue
            sm = (
                np.roll(pts, -2, axis=0)
                + 2.0 * np.roll(pts, -1, axis=0)
                + 3.0 * pts
                + 2.0 * np.roll(pts, 1, axis=0)
                + np.roll(pts, 2, axis=0)
            ) / 9.0
            _draw_dashed_polyline(
                dark_draw,
                hi_draw,
                [(float(q[0]), float(q[1])) for q in sm],
                pitch=pitch,
                dash=dash,
                groove_width=gw,
                stitch_width=sw,
                closed=True,
                groove_only=bool(p.get("seam_groove_only", False)),
            )
            any_drawn = True

    if not any_drawn:
        return np.zeros((height, width), dtype=np.float32), np.zeros((height, width), dtype=np.float32)
    blur_r = max(0.45, width / 1200.0)
    dark_img = dark_img.filter(ImageFilter.GaussianBlur(radius=blur_r))
    hi_img = hi_img.filter(ImageFilter.GaussianBlur(radius=blur_r))
    return (
        np.asarray(dark_img, dtype=np.float32) / 255.0,
        np.asarray(hi_img, dtype=np.float32) / 255.0,
    )


# ---------------------------------------------------------------------------
# Explicit seam-line layer renderer (used by detail_recipe for texture-level seam_lines)
# ---------------------------------------------------------------------------

SEAM_LINE_PARAMS: dict[str, ParamSpec] = {
    "pitch_px": ParamSpec("float", 12.0, 3.0, 128.0),
    "dash_px": ParamSpec("float", 5.5, 1.0, 64.0),
    "width_px": ParamSpec("float", 1.7, 0.5, 16.0),
    "groove_only": ParamSpec("bool", False),
    "dark_opacity": ParamSpec("float", 0.28, 0.0, 1.0),
    "hi_opacity": ParamSpec("float", 0.14, 0.0, 1.0),
    "dark_rgb": ParamSpec("rgb", [30, 20, 12]),
    "hi_rgb": ParamSpec("rgb", [235, 215, 185]),
}


def validate_params(raw: dict[str, Any], schema: dict[str, ParamSpec], context: str) -> dict[str, Any]:
    """Validate and merge user parameter dict against a ParamSpec schema."""
    if not isinstance(raw, dict):
        raise ValueError(f"{context}: params must be an object")
    out = {k: spec.default for k, spec in schema.items()}
    for k, v in raw.items():
        if k not in schema:
            valid = ", ".join(sorted(schema.keys()))
            raise ValueError(f"{context}: unknown parameter '{k}' (valid: {valid})")
        spec = schema[k]
        if spec.kind == "bool":
            if not isinstance(v, bool):
                raise ValueError(f"{context}: parameter '{k}' must be a boolean")
            out[k] = v
        elif spec.kind == "int":
            if not isinstance(v, int) or isinstance(v, bool):
                raise ValueError(f"{context}: parameter '{k}' must be an integer")
            if (spec.lo is not None and v < spec.lo) or (spec.hi is not None and v > spec.hi):
                raise ValueError(f"{context}: parameter '{k}'={v} outside [{spec.lo}, {spec.hi}]")
            out[k] = v
        elif spec.kind == "float":
            if not isinstance(v, (int, float)) or isinstance(v, bool) or not math.isfinite(float(v)):
                raise ValueError(f"{context}: parameter '{k}' must be a finite number")
            fv = float(v)
            if (spec.lo is not None and fv < spec.lo) or (spec.hi is not None and fv > spec.hi):
                raise ValueError(f"{context}: parameter '{k}'={fv} outside [{spec.lo}, {spec.hi}]")
            out[k] = fv
        elif spec.kind == "rgb":
            if (
                not isinstance(v, (list, tuple))
                or len(v) != 3
                or not all(isinstance(c, int) and not isinstance(c, bool) and 0 <= c <= 255 for c in v)
            ):
                raise ValueError(f"{context}: parameter '{k}' must be [r, g, b] integers in 0..255")
            out[k] = [int(c) for c in v]
        else:
            raise ValueError(f"internal error: unknown param kind {spec.kind}")
    return out


def render_seam_lines_for_region(
    seam_lines: list[dict],
    region_map: np.ndarray,
    region_id: int,
    label_prefix: str,
) -> list[LayerOutput]:
    """Render explicit UV polylines (seam_lines) belonging to region_id."""
    if not seam_lines:
        return []
    h, w = region_map.shape
    active = region_map == region_id
    if not np.any(active):
        return []

    unit = max(min(w, h) / 1024.0, 0.34)
    dark_img = Image.new("L", (w, h), 0)
    hi_img = Image.new("L", (w, h), 0)
    dark_draw = ImageDraw.Draw(dark_img)
    hi_draw = ImageDraw.Draw(hi_img)

    # Use the last line's colours/opacities (typically uniform per region, or default).
    dark_op = 0.0
    hi_op = 0.0
    dark_rgb = (30, 20, 12)
    hi_rgb = (235, 215, 185)
    any_hi = False

    for idx, line in enumerate(seam_lines):
        pts_uv = line.get("points")
        if not isinstance(pts_uv, list) or len(pts_uv) < 2:
            raise ValueError(f"seam_line #{idx} needs at least 2 [u, v] points")
        pts_px = []
        for pt in pts_uv:
            if not isinstance(pt, (list, tuple)) or len(pt) != 2:
                raise ValueError(f"seam_line #{idx} invalid point {pt!r}")
            pts_px.append((float(pt[0]) * w, float(pt[1]) * h))
        p = validate_params(line.get("params", {}), SEAM_LINE_PARAMS, f"seam_line #{idx}")
        _draw_dashed_polyline(
            dark_draw,
            hi_draw,
            pts_px,
            pitch=max(4.5, p["pitch_px"] * unit),
            dash=max(2.0, p["dash_px"] * unit),
            groove_width=max(1.0, p["width_px"] * unit),
            stitch_width=max(1.0, p["width_px"] * unit),
            closed=False,
            groove_only=bool(p["groove_only"]),
        )
        dark_op = max(dark_op, float(p["dark_opacity"]))
        if not p["groove_only"] and float(p["hi_opacity"]) > 0.0:
            hi_op = max(hi_op, float(p["hi_opacity"]))
            any_hi = True
        dark_rgb = tuple(p["dark_rgb"])
        hi_rgb = tuple(p["hi_rgb"])

    blur_r = max(0.45, w / 1200.0)
    dark_a = np.asarray(dark_img.filter(ImageFilter.GaussianBlur(radius=blur_r)), dtype=np.float32) / 255.0
    hi_a = np.asarray(hi_img.filter(ImageFilter.GaussianBlur(radius=blur_r)), dtype=np.float32) / 255.0

    out: list[LayerOutput] = []
    if dark_op > 0.0 and np.any(dark_a[active] > 0):
        out.append(LayerOutput(
            f"{label_prefix}_seam_lines.png",
            "multiply",
            dark_op,
            region_id,
            _make_tint_alpha_rgba(dark_rgb, dark_a, active),
        ))
    if any_hi and hi_op > 0.0 and np.any(hi_a[active] > 0):
        out.append(LayerOutput(
            f"{label_prefix}_seam_lines_hi.png",
            "screen",
            hi_op,
            region_id,
            _make_tint_alpha_rgba(hi_rgb, hi_a, active),
        ))
    return out


# ---------------------------------------------------------------------------
# Registered material generators
# ---------------------------------------------------------------------------

def _gen_none(shapes, region_map, unpadded_region_map, region_id, seed_key, rparams) -> list[LayerOutput]:
    return []


def _gen_fur(shapes, region_map, unpadded_region_map, region_id, seed_key, rparams) -> list[LayerOutput]:
    h, w = region_map.shape
    active = region_map == region_id
    if not np.any(active):
        return []
    unit = min(w, h) / 1024.0
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    field = np.zeros((h, w), dtype=np.float32)

    for idx, s in enumerate(shapes):
        smask = s["mask"]
        if not np.any(smask):
            continue
        p = s["params"]
        angle = float(p["flow_deg"])
        strength = float(p["strength"])
        s_len = max(3.5, float(p["strand_length"]) * unit)
        s_wid = max(1.5, float(p["strand_width"]) * unit)
        warp = float(p["warp_amp"]) * unit
        macro_w = float(p["macro_weight"])
        s_base = seed_from(seed_key, "fur", s["name"], str(idx))

        ys, xs = np.where(smask)
        y0, y1 = int(ys.min()), int(ys.max()) + 1
        x0, x1 = int(xs.min()), int(xs.max()) + 1
        sx = xx[y0:y1, x0:x1]
        sy = yy[y0:y1, x0:x1]
        sub_m = smask[y0:y1, x0:x1]

        # Fine short primary hair strands (dominant: preserves underlying stripes/markings).
        fine = _fbm_aniso(
            sx, sy, angle,
            scale_along=s_len,
            scale_across=s_wid,
            seed=s_base,
            warp_amp=warp,
            warp_scale=max(10.0, s_len * 1.4),
        )
        # Slightly broader nested hair locks for smooth mip transitions, kept short and crisp.
        mid = _fbm_aniso(
            sx, sy, angle + 2.0,
            scale_along=s_len * 1.45,
            scale_across=s_wid * 1.75,
            seed=s_base ^ 0x1F2E3D4C,
            warp_amp=warp * 1.15,
            warp_scale=max(12.0, s_len * 1.8),
        )
        # Very low-amplitude soft tuft modulation so macro stripes stay completely intact.
        macro = _fbm_aniso(
            sx, sy, angle,
            scale_along=s_len * 2.5,
            scale_across=s_wid * 4.0,
            seed=s_base ^ 0x77119933,
        )
        combined = (1.0 - macro_w) * (0.64 * fine + 0.36 * mid) + macro_w * macro
        combined = _normalize_in_mask(combined, sub_m) * strength
        field[y0:y1, x0:x1][sub_m] = combined[sub_m]

    fade = _compute_edge_fade(active, unpadded_region_map == region_id, shapes, float(rparams["edge_fade_px"]), unit)
    img = _make_overlay_rgba(field, active, amplitude=float(rparams["contrast"]), alpha_weight=fade)
    return [LayerOutput("fur.png", "overlay", float(rparams["opacity"]), region_id, img)]


def _gen_leather(shapes, region_map, unpadded_region_map, region_id, seed_key, rparams) -> list[LayerOutput]:
    h, w = region_map.shape
    active = region_map == region_id
    if not np.any(active):
        return []

    unit = min(w, h) / 1024.0
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    field = np.zeros((h, w), dtype=np.float32)

    for idx, s in enumerate(shapes):
        smask = s["mask"]
        if not np.any(smask):
            continue
        p = s["params"]
        strength = float(p["strength"])
        # Fine isotropic Voronoi/Worley pebbled cells (zero right-angled grid lines).
        cell_px = max(2.6, float(p["grain_size"]) * max(unit, 0.35))
        s_base = seed_from(seed_key, "leather", s["name"], str(idx))

        ys, xs = np.where(smask)
        y0, y1 = int(ys.min()), int(ys.max()) + 1
        x0, x1 = int(xs.min()), int(xs.max()) + 1
        sx = xx[y0:y1, x0:x1]
        sy = yy[y0:y1, x0:x1]
        sub_m = smask[y0:y1, x0:x1]

        fine_pebble = _voronoi_pebble(sx, sy, cell_px=cell_px, seed=s_base, jitter=0.88)
        sub_pebble = _voronoi_pebble(sx, sy, cell_px=cell_px * 1.85, seed=s_base ^ 0xA1B2, jitter=0.84)
        grain = 0.72 * fine_pebble + 0.28 * sub_pebble

        macro_amp = float(p["macro_variation"])
        if macro_amp > 0.0:
            m_scale = max(14.0, cell_px * 5.0)
            macro = _value_noise(
                sx / m_scale, sy / m_scale,
                max(8, int(round(sx.shape[1] / m_scale)) * 2),
                max(8, int(round(sx.shape[0] / m_scale)) * 2),
                s_base ^ 0x4488,
            )
            grain = grain + macro * macro_amp

        grain = _normalize_in_mask(grain, sub_m) * strength
        field[y0:y1, x0:x1][sub_m] = grain[sub_m]

    fade = _compute_edge_fade(active, unpadded_region_map == region_id, shapes, float(rparams["edge_fade_px"]), unit)
    grain_img = _make_overlay_rgba(field, active, amplitude=float(rparams["contrast"]), alpha_weight=fade)
    layers: list[LayerOutput] = [
        LayerOutput("leather_grain.png", "overlay", float(rparams["opacity"]), region_id, grain_img),
    ]

    dark_a, hi_a = _render_contour_seams(shapes, w, h, unit)
    seam_dark_op = float(rparams["seam_dark_opacity"])
    seam_hi_op = float(rparams["seam_hi_opacity"])
    if seam_dark_op > 0.0 and np.any(dark_a[active] > 0):
        layers.append(LayerOutput(
            "leather_seams.png", "multiply", seam_dark_op, region_id,
            _make_tint_alpha_rgba(tuple(rparams["seam_dark_rgb"]), dark_a, active),
        ))
    if seam_hi_op > 0.0 and np.any(hi_a[active] > 0):
        layers.append(LayerOutput(
            "leather_stitch_hi.png", "screen", seam_hi_op, region_id,
            _make_tint_alpha_rgba(tuple(rparams["seam_hi_rgb"]), hi_a, active),
        ))
    return layers


def _gen_cloth(shapes, region_map, unpadded_region_map, region_id, seed_key, rparams) -> list[LayerOutput]:
    h, w = region_map.shape
    active = region_map == region_id
    if not np.any(active):
        return []

    unit = min(w, h) / 512.0
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    field = np.zeros((h, w), dtype=np.float32)

    for idx, s in enumerate(shapes):
        smask = s["mask"]
        if not np.any(smask):
            continue
        p = s["params"]
        strength = float(p["strength"])
        angle = float(p["flow_deg"])
        period = max(2.8, float(p["weave_period"]) * max(unit, 0.5))
        fold_w = float(p["fold_weight"])
        s_base = seed_from(seed_key, "cloth", s["name"], str(idx))

        ys, xs = np.where(smask)
        y0, y1 = int(ys.min()), int(ys.max()) + 1
        x0, x1 = int(xs.min()), int(xs.max()) + 1
        sx = xx[y0:y1, x0:x1]
        sy = yy[y0:y1, x0:x1]
        sub_m = smask[y0:y1, x0:x1]

        rad = math.radians(angle)
        ca, sa = math.cos(rad), math.sin(rad)
        u_rot = sx * ca + sy * sa
        v_rot = -sx * sa + sy * ca

        warp = np.cos(2.0 * math.pi * u_rot / period)
        weft = np.cos(2.0 * math.pi * v_rot / period)
        twill = np.cos(2.0 * math.pi * (u_rot + v_rot) / (period * 1.5))
        slub = 0.78 + 0.22 * _value_noise(sx / (18.0 * max(unit, 0.5)), sy / (18.0 * max(unit, 0.5)), 24, 24, s_base ^ 0x11)
        weave = (0.38 * warp + 0.32 * weft + 0.30 * twill) * slub

        if fold_w > 0.0:
            folds = _fbm_aniso(
                sx, sy, angle + 5.0,
                scale_along=62.0 * max(unit, 0.5),
                scale_across=24.0 * max(unit, 0.5),
                seed=s_base ^ 0x4455,
                warp_amp=8.0 * max(unit, 0.5),
                warp_scale=44.0 * max(unit, 0.5),
            )
            combined = (1.0 - fold_w) * weave + fold_w * folds
        else:
            combined = weave
        combined = _normalize_in_mask(combined, sub_m) * strength
        field[y0:y1, x0:x1][sub_m] = combined[sub_m]

    fade = _compute_edge_fade(active, unpadded_region_map == region_id, shapes, float(rparams["edge_fade_px"]), min(w, h) / 1024.0)
    weave_img = _make_overlay_rgba(field, active, amplitude=float(rparams["contrast"]), alpha_weight=fade)
    layers: list[LayerOutput] = [
        LayerOutput("cloth_weave.png", "overlay", float(rparams["opacity"]), region_id, weave_img),
    ]

    dark_a, hi_a = _render_contour_seams(shapes, w, h, min(w, h) / 1024.0)
    seam_dark_op = float(rparams["seam_dark_opacity"])
    seam_hi_op = float(rparams["seam_hi_opacity"])
    if seam_dark_op > 0.0 and np.any(dark_a[active] > 0):
        layers.append(LayerOutput(
            "cloth_seams.png", "multiply", seam_dark_op, region_id,
            _make_tint_alpha_rgba(tuple(rparams["seam_dark_rgb"]), dark_a, active),
        ))
    if seam_hi_op > 0.0 and np.any(hi_a[active] > 0):
        layers.append(LayerOutput(
            "cloth_stitch_hi.png", "screen", seam_hi_op, region_id,
            _make_tint_alpha_rgba(tuple(rparams["seam_hi_rgb"]), hi_a, active),
        ))
    return layers


def _gen_metal(shapes, region_map, unpadded_region_map, region_id, seed_key, rparams) -> list[LayerOutput]:
    """Plausible brushed metal finish with optional faint interior micro-scratches (no wireframe outlines)."""
    h, w = region_map.shape
    active = region_map == region_id
    if not np.any(active):
        return []

    unit = min(w, h) / 1024.0
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    brush_field = np.zeros((h, w), dtype=np.float32)
    scratch_img = Image.new("L", (w, h), 0)
    sdraw = ImageDraw.Draw(scratch_img)
    any_scratches = False

    for idx, s in enumerate(shapes):
        smask = s["mask"]
        if not np.any(smask):
            continue
        p = s["params"]
        angle = float(p["flow_deg"])
        strength = float(p["strength"])
        b_len = max(6.0, float(p["brush_length"]) * max(unit, 0.35))
        b_wid = max(1.6, float(p["brush_width"]) * max(unit, 0.35))
        s_base = seed_from(seed_key, "metal", s["name"], str(idx))

        ys, xs = np.where(smask)
        y0, y1 = int(ys.min()), int(ys.max()) + 1
        x0, x1 = int(xs.min()), int(xs.max()) + 1
        b = _fbm_aniso(
            xx[y0:y1, x0:x1], yy[y0:y1, x0:x1], angle,
            scale_along=b_len,
            scale_across=b_wid,
            seed=s_base,
        )
        b = _normalize_in_mask(b, smask[y0:y1, x0:x1]) * strength
        brush_field[y0:y1, x0:x1][smask[y0:y1, x0:x1]] = b[smask[y0:y1, x0:x1]]

        n_scratches = int(p["scratches"])
        if n_scratches > 0:
            # Keep micro-scratches strictly inside the eroded interior (never on polygon rims).
            inner = _erode_binary(s["unpadded_mask"], max(2, int(round(3.0 * max(unit, 0.4)))))
            iys, ixs = np.where(inner)
            if len(iys) > 8:
                rng = np.random.default_rng(s_base ^ 0xC0FFEE)
                for _ in range(n_scratches):
                    pick = int(rng.integers(0, len(iys)))
                    cx, cy = float(ixs[pick]), float(iys[pick])
                    ang = float(rng.uniform(0.0, math.pi))
                    length = float(rng.uniform(5.0, 14.0)) * max(unit, 0.4)
                    dx, dy = math.cos(ang) * length * 0.5, math.sin(ang) * length * 0.5
                    sdraw.line(
                        [(cx - dx, cy - dy), (cx + dx, cy + dy)],
                        fill=int(rng.integers(75, 135)),
                        width=1,
                    )
                    any_scratches = True

    fade = _compute_edge_fade(active, unpadded_region_map == region_id, shapes, float(rparams["edge_fade_px"]), unit)
    brush_img = _make_overlay_rgba(brush_field, active, amplitude=float(rparams["contrast"]), alpha_weight=fade)
    layers: list[LayerOutput] = [
        LayerOutput("metal_brush.png", "overlay", float(rparams["opacity"]), region_id, brush_img),
    ]

    scratch_op = float(rparams["scratch_opacity"])
    if any_scratches and scratch_op > 0.0:
        scratch_img = scratch_img.filter(ImageFilter.GaussianBlur(radius=max(0.45, 0.65 * max(unit, 0.4))))
        scratch_a = (np.asarray(scratch_img, dtype=np.float32) / 255.0) * fade
        layers.append(LayerOutput(
            "metal_scratches.png", "screen", scratch_op, region_id,
            _make_tint_alpha_rgba((235, 240, 248), scratch_a, active),
        ))
    return layers


def _gen_rubber(shapes, region_map, unpadded_region_map, region_id, seed_key, rparams) -> list[LayerOutput]:
    """Fine matte rubber grain with optional moulded tread ribs."""
    h, w = region_map.shape
    active = region_map == region_id
    if not np.any(active):
        return []

    unit = min(w, h) / 1024.0
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    field = np.zeros((h, w), dtype=np.float32)
    tread_dark = np.zeros((h, w), dtype=np.float32)
    any_tread = False

    for idx, s in enumerate(shapes):
        smask = s["mask"]
        if not np.any(smask):
            continue
        p = s["params"]
        strength = float(p["strength"])
        cell_px = max(2.5, float(p["grain_size"]) * max(unit, 0.35))
        s_base = seed_from(seed_key, "rubber", s["name"], str(idx))

        ys, xs = np.where(smask)
        y0, y1 = int(ys.min()), int(ys.max()) + 1
        x0, x1 = int(xs.min()), int(xs.max()) + 1
        sx = xx[y0:y1, x0:x1]
        sy = yy[y0:y1, x0:x1]
        sub_m = smask[y0:y1, x0:x1]

        stipple = _voronoi_pebble(sx, sy, cell_px=cell_px, seed=s_base, jitter=0.90)
        tread_period = float(p["tread_period"])
        if tread_period > 0.0:
            rad = math.radians(float(p["flow_deg"]))
            coord = sx * math.cos(rad) + sy * math.sin(rad)
            tp = max(5.0, tread_period * max(unit, 0.35))
            tread = np.cos(2.0 * math.pi * coord / tp)
            combined = 0.55 * stipple + 0.45 * np.tanh(tread * 1.6)
            g_a = np.clip((-tread - 0.35) / 0.65, 0.0, 1.0)
            tread_dark[y0:y1, x0:x1][sub_m] = g_a[sub_m]
            any_tread = True
        else:
            combined = stipple

        combined = _normalize_in_mask(combined, sub_m) * strength
        field[y0:y1, x0:x1][sub_m] = combined[sub_m]

    fade = _compute_edge_fade(active, unpadded_region_map == region_id, shapes, float(rparams["edge_fade_px"]), unit)
    grain_img = _make_overlay_rgba(field, active, amplitude=float(rparams["contrast"]), alpha_weight=fade)
    layers: list[LayerOutput] = [
        LayerOutput("rubber_grain.png", "overlay", float(rparams["opacity"]), region_id, grain_img),
    ]
    if any_tread and float(rparams["tread_opacity"]) > 0.0:
        layers.append(LayerOutput(
            "rubber_tread.png", "multiply", float(rparams["tread_opacity"]), region_id,
            _make_tint_alpha_rgba((24, 24, 28), tread_dark * fade, active),
        ))
    return layers


def _gen_pad(shapes, region_map, unpadded_region_map, region_id, seed_key, rparams) -> list[LayerOutput]:
    """Ultra-subtle organic matte micro-grain for soft pads/nose surfaces."""
    h, w = region_map.shape
    active = region_map == region_id
    if not np.any(active) or float(rparams["opacity"]) <= 0.0:
        return []

    unit = min(w, h) / 1024.0
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    field = np.zeros((h, w), dtype=np.float32)

    for idx, s in enumerate(shapes):
        smask = s["mask"]
        if not np.any(smask):
            continue
        p = s["params"]
        strength = float(p["strength"])
        cell_px = max(2.4, float(p["grain_size"]) * max(unit, 0.35))
        s_base = seed_from(seed_key, "pad", s["name"], str(idx))

        ys, xs = np.where(smask)
        y0, y1 = int(ys.min()), int(ys.max()) + 1
        x0, x1 = int(xs.min()), int(xs.max()) + 1
        sub_m = smask[y0:y1, x0:x1]
        grain = _voronoi_pebble(xx[y0:y1, x0:x1], yy[y0:y1, x0:x1], cell_px=cell_px, seed=s_base, jitter=0.90)
        grain = _normalize_in_mask(grain, sub_m) * strength
        field[y0:y1, x0:x1][sub_m] = grain[sub_m]

    fade = _compute_edge_fade(active, unpadded_region_map == region_id, shapes, float(rparams["edge_fade_px"]), unit)
    img = _make_overlay_rgba(field, active, amplitude=float(rparams["contrast"]), alpha_weight=fade)
    return [LayerOutput("pad_grain.png", "overlay", float(rparams["opacity"]), region_id, img)]


def _gen_wood(shapes, region_map, unpadded_region_map, region_id, seed_key, rparams) -> list[LayerOutput]:
    """Directional fibrous wood grain with gentle organic ring distortion."""
    h, w = region_map.shape
    active = region_map == region_id
    if not np.any(active):
        return []

    unit = min(w, h) / 512.0
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    field = np.zeros((h, w), dtype=np.float32)

    for idx, s in enumerate(shapes):
        smask = s["mask"]
        if not np.any(smask):
            continue
        p = s["params"]
        angle = float(p["flow_deg"])
        strength = float(p["strength"])
        g_len = max(10.0, float(p["grain_length"]) * max(unit, 0.45))
        g_wid = max(2.2, float(p["grain_width"]) * max(unit, 0.45))
        warp = float(p["ring_warp"]) * max(unit, 0.45)
        s_base = seed_from(seed_key, "wood", s["name"], str(idx))

        ys, xs = np.where(smask)
        y0, y1 = int(ys.min()), int(ys.max()) + 1
        x0, x1 = int(xs.min()), int(xs.max()) + 1
        sx = xx[y0:y1, x0:x1]
        sy = yy[y0:y1, x0:x1]
        sub_m = smask[y0:y1, x0:x1]

        fibres = _fbm_aniso(
            sx, sy, angle,
            scale_along=g_len,
            scale_across=g_wid,
            seed=s_base,
            warp_amp=warp,
            warp_scale=max(16.0, g_len * 0.9),
        )
        # Subtle growth-ring banding across grain.
        rad = math.radians(angle)
        across = -sx * math.sin(rad) + sy * math.cos(rad)
        rings = np.sin(2.0 * math.pi * (across + fibres * warp * 0.8) / max(6.0, g_wid * 3.8))
        combined = 0.68 * fibres + 0.32 * rings
        combined = _normalize_in_mask(combined, sub_m) * strength
        field[y0:y1, x0:x1][sub_m] = combined[sub_m]

    fade = _compute_edge_fade(active, unpadded_region_map == region_id, shapes, float(rparams["edge_fade_px"]), min(w, h) / 1024.0)
    img = _make_overlay_rgba(field, active, amplitude=float(rparams["contrast"]), alpha_weight=fade)
    return [LayerOutput("wood_grain.png", "overlay", float(rparams["opacity"]), region_id, img)]


def _gen_painted_metal(shapes, region_map, unpadded_region_map, region_id, seed_key, rparams) -> list[LayerOutput]:
    """Fine non-directional satin enamel / powder-coat micro-finish for painted metal panels."""
    h, w = region_map.shape
    active = region_map == region_id
    if not np.any(active) or float(rparams["opacity"]) <= 0.0:
        return []

    unit = min(w, h) / 1024.0
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    field = np.zeros((h, w), dtype=np.float32)

    for idx, s in enumerate(shapes):
        smask = s["mask"]
        if not np.any(smask):
            continue
        p = s["params"]
        strength = float(p["strength"])
        fine_scale = max(2.0, float(p["speckle_size"]) * max(unit, 0.35))
        macro_w = float(p["macro_variation"])
        s_base = seed_from(seed_key, "painted_metal", s["name"], str(idx))

        ys, xs = np.where(smask)
        y0, y1 = int(ys.min()), int(ys.max()) + 1
        x0, x1 = int(xs.min()), int(xs.max()) + 1
        sub_m = smask[y0:y1, x0:x1]
        sx = xx[y0:y1, x0:x1]
        sy = yy[y0:y1, x0:x1]

        pu = max(8, int(round(w / fine_scale)))
        pv = max(8, int(round(h / fine_scale)))
        fine = _value_noise(sx / fine_scale, sy / fine_scale, pu, pv, s_base)
        if macro_w > 0.0:
            ms = max(14.0, fine_scale * 7.0)
            mpu = max(4, int(round(w / ms)))
            mpv = max(4, int(round(h / ms)))
            macro = _value_noise(sx / ms, sy / ms, mpu, mpv, s_base ^ 0x33F1)
            combined = (1.0 - macro_w) * fine + macro_w * macro
        else:
            combined = fine
        combined = _normalize_in_mask(combined, sub_m) * strength
        field[y0:y1, x0:x1][sub_m] = combined[sub_m]

    fade = _compute_edge_fade(active, unpadded_region_map == region_id, shapes, float(rparams["edge_fade_px"]), unit)
    img = _make_overlay_rgba(field, active, amplitude=float(rparams["contrast"]), alpha_weight=fade)
    return [LayerOutput("painted_metal.png", "overlay", float(rparams["opacity"]), region_id, img)]


def _gen_hide(shapes, region_map, unpadded_region_map, region_id, seed_key, rparams) -> list[LayerOutput]:
    """Organic dual-scale mottled hide / scaled skin grain for biological surfaces."""
    h, w = region_map.shape
    active = region_map == region_id
    if not np.any(active) or float(rparams["opacity"]) <= 0.0:
        return []

    unit = min(w, h) / 1024.0
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    field = np.zeros((h, w), dtype=np.float32)

    for idx, s in enumerate(shapes):
        smask = s["mask"]
        if not np.any(smask):
            continue
        p = s["params"]
        strength = float(p["strength"])
        cell_px = max(2.8, float(p["scale_size"]) * max(unit, 0.40))
        macro_w = float(p["mottle_weight"])
        s_base = seed_from(seed_key, "hide", s["name"], str(idx))

        ys, xs = np.where(smask)
        y0, y1 = int(ys.min()), int(ys.max()) + 1
        x0, x1 = int(xs.min()), int(xs.max()) + 1
        sub_m = smask[y0:y1, x0:x1]
        sx = xx[y0:y1, x0:x1]
        sy = yy[y0:y1, x0:x1]

        coarse = _voronoi_pebble(sx, sy, cell_px=cell_px, seed=s_base, jitter=0.82)
        fine = _voronoi_pebble(sx, sy, cell_px=max(2.2, cell_px * 0.48), seed=s_base ^ 0x61A7, jitter=0.90)
        grain = 0.68 * coarse + 0.32 * fine
        if macro_w > 0.0:
            ms = max(12.0, cell_px * 3.5)
            mpu = max(4, int(round(w / ms)))
            mpv = max(4, int(round(h / ms)))
            mottle = _value_noise(sx / ms, sy / ms, mpu, mpv, s_base ^ 0x91D3)
            grain = (1.0 - macro_w) * grain + macro_w * (0.5 + 0.5 * mottle)
        grain = _normalize_in_mask(grain, sub_m) * strength
        field[y0:y1, x0:x1][sub_m] = grain[sub_m]

    fade = _compute_edge_fade(active, unpadded_region_map == region_id, shapes, float(rparams["edge_fade_px"]), unit)
    img = _make_overlay_rgba(field, active, amplitude=float(rparams["contrast"]), alpha_weight=fade)
    return [LayerOutput("hide_grain.png", "overlay", float(rparams["opacity"]), region_id, img)]


# ---------------------------------------------------------------------------
# Public generator registry
# ---------------------------------------------------------------------------

GENERATORS: dict[str, MaterialGenerator] = {
    "none": MaterialGenerator(
        name="none",
        description="No procedural layers (reserves a region ID in the mask for smooth features or renderer materials).",
        params={},
        generate=_gen_none,
    ),
    "gloss": MaterialGenerator(
        name="gloss",
        description="No procedural layers; smooth glossy dielectric surface (optics, lacquer, glass).",
        params={},
        generate=_gen_none,
    ),
    "polished_metal": MaterialGenerator(
        name="polished_metal",
        description="No procedural colour grain; leaves plain metal colour untouched for smooth, mirror-like polished metal.",
        params={
            "flow_deg": ParamSpec("float", 0.0, -360.0, 360.0),
        },
        generate=_gen_none,
    ),
    "fur": MaterialGenerator(
        name="fur",
        description="Short, fine directional fur strands with gentle organic curve and smooth edge feathering.",
        params={
            "flow_deg": ParamSpec("float", 90.0, -360.0, 360.0),
            "strength": ParamSpec("float", 1.0, 0.0, 2.0),
            "strand_length": ParamSpec("float", 16.0, 4.0, 128.0),
            "strand_width": ParamSpec("float", 2.8, 1.2, 32.0),
            "warp_amp": ParamSpec("float", 1.8, 0.0, 32.0),
            "macro_weight": ParamSpec("float", 0.14, 0.0, 0.8),
            "contrast": ParamSpec("float", 28.0, 0.0, 96.0),
            "opacity": ParamSpec("float", 0.26, 0.0, 1.0),
            "edge_fade_px": ParamSpec("float", 10.0, 0.0, 64.0),
            "fade_shape_edges": ParamSpec("bool", False),
        },
        generate=_gen_fur,
    ),
    "leather": MaterialGenerator(
        name="leather",
        description="Fine isotropic organic Voronoi leather grain with low contrast and opt-in stitched seams.",
        params={
            "flow_deg": ParamSpec("float", 0.0, -360.0, 360.0),
            "strength": ParamSpec("float", 1.0, 0.0, 2.0),
            "grain_size": ParamSpec("float", 5.5, 2.0, 32.0),
            "macro_variation": ParamSpec("float", 0.08, 0.0, 0.6),
            "contrast": ParamSpec("float", 24.0, 0.0, 96.0),
            "opacity": ParamSpec("float", 0.24, 0.0, 1.0),
            "edge_fade_px": ParamSpec("float", 6.0, 0.0, 64.0),
            "fade_shape_edges": ParamSpec("bool", False),
            "contour_seams": ParamSpec("bool", False),
            "seam_inset_px": ParamSpec("float", 6.5, 1.0, 48.0),
            "seam_pitch_px": ParamSpec("float", 12.0, 3.0, 128.0),
            "seam_dash_px": ParamSpec("float", 5.5, 1.0, 64.0),
            "seam_groove_only": ParamSpec("bool", False),
            "seam_dark_opacity": ParamSpec("float", 0.24, 0.0, 1.0),
            "seam_hi_opacity": ParamSpec("float", 0.14, 0.0, 1.0),
            "seam_dark_rgb": ParamSpec("rgb", [28, 17, 10]),
            "seam_hi_rgb": ParamSpec("rgb", [235, 205, 160]),
        },
        generate=_gen_leather,
    ),
    "cloth": MaterialGenerator(
        name="cloth",
        description="Diagonal twill/canvas weave with subtle organic slub, soft drape folds, and opt-in seams.",
        params={
            "flow_deg": ParamSpec("float", 0.0, -360.0, 360.0),
            "strength": ParamSpec("float", 1.0, 0.0, 2.0),
            "weave_period": ParamSpec("float", 4.6, 2.0, 32.0),
            "fold_weight": ParamSpec("float", 0.30, 0.0, 0.9),
            "contrast": ParamSpec("float", 26.0, 0.0, 96.0),
            "opacity": ParamSpec("float", 0.28, 0.0, 1.0),
            "edge_fade_px": ParamSpec("float", 6.0, 0.0, 64.0),
            "fade_shape_edges": ParamSpec("bool", False),
            "contour_seams": ParamSpec("bool", False),
            "seam_inset_px": ParamSpec("float", 7.0, 1.0, 48.0),
            "seam_pitch_px": ParamSpec("float", 11.0, 3.0, 128.0),
            "seam_dash_px": ParamSpec("float", 5.5, 1.0, 64.0),
            "seam_groove_only": ParamSpec("bool", False),
            "seam_dark_opacity": ParamSpec("float", 0.26, 0.0, 1.0),
            "seam_hi_opacity": ParamSpec("float", 0.14, 0.0, 1.0),
            "seam_dark_rgb": ParamSpec("rgb", [24, 24, 22]),
            "seam_hi_rgb": ParamSpec("rgb", [210, 228, 226]),
        },
        generate=_gen_cloth,
    ),
    "metal": MaterialGenerator(
        name="metal",
        description="Subtle directional brushed metal finish with optional faint interior hairline scratches.",
        params={
            "flow_deg": ParamSpec("float", 0.0, -360.0, 360.0),
            "strength": ParamSpec("float", 1.0, 0.0, 2.0),
            "brush_length": ParamSpec("float", 28.0, 4.0, 128.0),
            "brush_width": ParamSpec("float", 2.4, 1.0, 32.0),
            "contrast": ParamSpec("float", 18.0, 0.0, 96.0),
            "opacity": ParamSpec("float", 0.14, 0.0, 1.0),
            "scratches": ParamSpec("int", 2, 0, 64),
            "scratch_opacity": ParamSpec("float", 0.05, 0.0, 1.0),
            "edge_fade_px": ParamSpec("float", 5.0, 0.0, 64.0),
            "fade_shape_edges": ParamSpec("bool", False),
        },
        generate=_gen_metal,
    ),
    "rubber": MaterialGenerator(
        name="rubber",
        description="Matte isotropic Voronoi rubber grain with optional moulded tread ribs.",
        params={
            "flow_deg": ParamSpec("float", 0.0, -360.0, 360.0),
            "strength": ParamSpec("float", 1.0, 0.0, 2.0),
            "grain_size": ParamSpec("float", 4.5, 2.0, 32.0),
            "contrast": ParamSpec("float", 22.0, 0.0, 96.0),
            "opacity": ParamSpec("float", 0.22, 0.0, 1.0),
            "tread_period": ParamSpec("float", 0.0, 0.0, 128.0),
            "tread_opacity": ParamSpec("float", 0.18, 0.0, 1.0),
            "edge_fade_px": ParamSpec("float", 5.0, 0.0, 64.0),
            "fade_shape_edges": ParamSpec("bool", False),
        },
        generate=_gen_rubber,
    ),
    "pad": MaterialGenerator(
        name="pad",
        description="Ultra-subtle isotropic organic micro-grain for soft matte pads.",
        params={
            "strength": ParamSpec("float", 1.0, 0.0, 2.0),
            "grain_size": ParamSpec("float", 4.5, 2.0, 32.0),
            "contrast": ParamSpec("float", 14.0, 0.0, 96.0),
            "opacity": ParamSpec("float", 0.12, 0.0, 1.0),
            "edge_fade_px": ParamSpec("float", 6.0, 0.0, 64.0),
            "fade_shape_edges": ParamSpec("bool", False),
        },
        generate=_gen_pad,
    ),
    "wood": MaterialGenerator(
        name="wood",
        description="Directional fibrous wood grain with gentle organic ring distortion.",
        params={
            "flow_deg": ParamSpec("float", 0.0, -360.0, 360.0),
            "strength": ParamSpec("float", 1.0, 0.0, 2.0),
            "grain_length": ParamSpec("float", 46.0, 8.0, 256.0),
            "grain_width": ParamSpec("float", 4.2, 1.5, 48.0),
            "ring_warp": ParamSpec("float", 5.0, 0.0, 48.0),
            "contrast": ParamSpec("float", 28.0, 0.0, 96.0),
            "opacity": ParamSpec("float", 0.28, 0.0, 1.0),
            "edge_fade_px": ParamSpec("float", 5.0, 0.0, 64.0),
            "fade_shape_edges": ParamSpec("bool", False),
        },
        generate=_gen_wood,
    ),
    "painted_metal": MaterialGenerator(
        name="painted_metal",
        description="Fine non-directional satin enamel / powder-coat micro-finish for painted metal panels.",
        params={
            "strength": ParamSpec("float", 1.0, 0.0, 2.0),
            "speckle_size": ParamSpec("float", 3.6, 1.5, 24.0),
            "macro_variation": ParamSpec("float", 0.14, 0.0, 0.6),
            "contrast": ParamSpec("float", 16.0, 0.0, 96.0),
            "opacity": ParamSpec("float", 0.20, 0.0, 1.0),
            "edge_fade_px": ParamSpec("float", 4.0, 0.0, 64.0),
            "fade_shape_edges": ParamSpec("bool", False),
        },
        generate=_gen_painted_metal,
    ),
    "hide": MaterialGenerator(
        name="hide",
        description="Organic dual-scale mottled hide / scaled skin grain for biological surfaces.",
        params={
            "strength": ParamSpec("float", 1.0, 0.0, 2.0),
            "scale_size": ParamSpec("float", 9.0, 2.5, 36.0),
            "mottle_weight": ParamSpec("float", 0.18, 0.0, 0.6),
            "contrast": ParamSpec("float", 26.0, 0.0, 96.0),
            "opacity": ParamSpec("float", 0.30, 0.0, 1.0),
            "edge_fade_px": ParamSpec("float", 6.0, 0.0, 64.0),
            "fade_shape_edges": ParamSpec("bool", False),
        },
        generate=_gen_hide,
    ),
}


SHADER_PARAMS: dict[str, ParamSpec] = {
    "roughness": ParamSpec("float", 0.85, 0.03, 1.0),
    "specular": ParamSpec("float", 0.0, 0.0, 2.0),
    "f0": ParamSpec("float", 0.04, 0.0, 1.0),
    "metallic": ParamSpec("float", 0.0, 0.0, 1.0),
    "rim_sheen": ParamSpec("float", 0.0, 0.0, 1.5),
    "rim_power": ParamSpec("float", 3.0, 0.5, 8.0),
    "env_strength": ParamSpec("float", 0.0, 0.0, 2.5),
    "normal_strength": ParamSpec("float", 0.0, 0.0, 1.0),
    "aniso_strength": ParamSpec("float", 0.0, 0.0, 1.5),
    "height_strength": ParamSpec("float", 0.0, 0.0, 2.0),
}

DEFAULT_SHADER_PROFILES: dict[str, dict[str, float]] = {
    "none": {
        "roughness": 0.90,
        "specular": 0.0,
        "f0": 0.03,
        "metallic": 0.0,
        "rim_sheen": 0.0,
        "rim_power": 3.0,
        "env_strength": 0.0,
        "normal_strength": 0.0,
        "aniso_strength": 0.0,
        "height_strength": 0.60,
    },
    "gloss": {
        "roughness": 0.08,
        "specular": 1.85,
        "f0": 0.085,
        "metallic": 0.0,
        "rim_sheen": 0.0,
        "rim_power": 3.0,
        "env_strength": 1.15,
        "normal_strength": 0.0,
        "aniso_strength": 0.0,
        "height_strength": 0.85,
    },
    "polished_metal": {
        "roughness": 0.16,
        "specular": 1.60,
        "f0": 0.04,
        "metallic": 0.96,
        "rim_sheen": 0.0,
        "rim_power": 3.0,
        "env_strength": 1.45,
        "normal_strength": 0.0,
        "aniso_strength": 0.0,
        "height_strength": 1.00,
    },
    "fur": {
        "roughness": 0.86,
        "specular": 0.10,
        "f0": 0.025,
        "metallic": 0.0,
        "rim_sheen": 0.92,
        "rim_power": 2.0,
        "env_strength": 0.0,
        "normal_strength": 0.0,
        "aniso_strength": 0.0,
        "height_strength": 0.65,
    },
    "leather": {
        "roughness": 0.36,
        "specular": 1.45,
        "f0": 0.065,
        "metallic": 0.0,
        "rim_sheen": 0.0,
        "rim_power": 3.2,
        "env_strength": 0.72,
        "normal_strength": 0.04,
        "aniso_strength": 0.0,
        "height_strength": 1.10,
    },
    "cloth": {
        "roughness": 0.96,
        "specular": 0.02,
        "f0": 0.02,
        "metallic": 0.0,
        "rim_sheen": 0.28,
        "rim_power": 2.6,
        "env_strength": 0.0,
        "normal_strength": 0.0,
        "aniso_strength": 0.0,
        "height_strength": 0.90,
    },
    "metal": {
        "roughness": 0.28,
        "specular": 1.45,
        "f0": 0.04,
        "metallic": 0.92,
        "rim_sheen": 0.0,
        "rim_power": 3.0,
        "env_strength": 1.30,
        "normal_strength": 0.02,
        "aniso_strength": 0.45,
        "height_strength": 1.00,
    },
    "rubber": {
        "roughness": 0.58,
        "specular": 0.55,
        "f0": 0.048,
        "metallic": 0.0,
        "rim_sheen": 0.0,
        "rim_power": 3.0,
        "env_strength": 0.22,
        "normal_strength": 0.04,
        "aniso_strength": 0.0,
        "height_strength": 1.00,
    },
    "pad": {
        "roughness": 0.86,
        "specular": 0.08,
        "f0": 0.03,
        "metallic": 0.0,
        "rim_sheen": 0.0,
        "rim_power": 3.0,
        "env_strength": 0.0,
        "normal_strength": 0.0,
        "aniso_strength": 0.0,
        "height_strength": 0.65,
    },
    "wood": {
        "roughness": 0.78,
        "specular": 0.24,
        "f0": 0.04,
        "metallic": 0.0,
        "rim_sheen": 0.0,
        "rim_power": 3.0,
        "env_strength": 0.06,
        "normal_strength": 0.06,
        "aniso_strength": 0.0,
        "height_strength": 1.00,
    },
    "painted_metal": {
        "roughness": 0.36,
        "specular": 1.35,
        "f0": 0.065,
        "metallic": 0.32,
        "rim_sheen": 0.0,
        "rim_power": 3.0,
        "env_strength": 0.68,
        "normal_strength": 0.02,
        "aniso_strength": 0.0,
        "height_strength": 1.05,
    },
    "hide": {
        "roughness": 0.52,
        "specular": 0.65,
        "f0": 0.045,
        "metallic": 0.0,
        "rim_sheen": 0.18,
        "rim_power": 2.8,
        "env_strength": 0.22,
        "normal_strength": 0.06,
        "aniso_strength": 0.0,
        "height_strength": 0.95,
    },
}


MICRO_HEIGHT_MATERIALS = frozenset({"fur", "leather", "cloth", "rubber", "wood", "hide"})


def generate_material_micro_height(
    gen_name: str,
    shapes: list[dict],
    region_map: np.ndarray,
    region_id: int,
    seed_key: str,
    unpadded_region_map: np.ndarray | None = None,
) -> np.ndarray | None:
    """Synthesise deterministic, band-limited procedural micro-relief height for a material region.

    Returns a float32 array in signed height-delta units (0.0 = flat 128 in aux.r),
    feathered smoothly at polygon/region edges, or None for smooth/flat materials
    (polished_metal, metal, painted_metal, gloss, none, pad) that must remain 100% flat.
    """
    if gen_name not in MICRO_HEIGHT_MATERIALS:
        return None

    h, w = region_map.shape
    active = region_map == region_id
    out = np.zeros((h, w), dtype=np.float32)
    if not np.any(active) or not shapes:
        return out

    unit_1024 = min(w, h) / 1024.0
    unit_512 = min(w, h) / 512.0
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)

    for idx, s in enumerate(shapes):
        smask = s["mask"]
        if not np.any(smask):
            continue
        p = s["params"]
        strength = float(p.get("strength", 1.0))
        if strength <= 0.0:
            continue

        ys, xs = np.where(smask)
        y0, y1 = int(ys.min()), int(ys.max()) + 1
        x0, x1 = int(xs.min()), int(xs.max()) + 1
        sx = xx[y0:y1, x0:x1]
        sy = yy[y0:y1, x0:x1]
        sub_m = smask[y0:y1, x0:x1]

        if gen_name == "fur":
            angle = float(p.get("flow_deg", 90.0))
            s_len = max(3.5, float(p.get("strand_length", 16.0)) * unit_1024)
            s_wid = max(1.8, float(p.get("strand_width", 2.8)) * unit_1024)
            warp = float(p.get("warp_amp", 1.8)) * unit_1024
            s_base = seed_from(seed_key, "fur", s["name"], str(idx))
            fine = _fbm_aniso(
                sx, sy, angle,
                scale_along=s_len,
                scale_across=s_wid,
                seed=s_base,
                warp_amp=warp,
                warp_scale=max(10.0, s_len * 1.4),
            )
            mid = _fbm_aniso(
                sx, sy, angle + 2.0,
                scale_along=s_len * 1.5,
                scale_across=s_wid * 1.9,
                seed=s_base ^ 0x1F2E3D4C,
                warp_amp=warp * 1.15,
                warp_scale=max(12.0, s_len * 1.8),
            )
            field = _normalize_in_mask(0.62 * fine + 0.38 * mid, sub_m)
            amp, clip_lim = 0.24, 0.32
        elif gen_name == "leather":
            cell_px = max(2.6, float(p.get("grain_size", 5.5)) * max(unit_1024, 0.35))
            s_base = seed_from(seed_key, "leather", s["name"], str(idx))
            fine_pebble = _voronoi_pebble(sx, sy, cell_px=cell_px, seed=s_base, jitter=0.88)
            sub_pebble = _voronoi_pebble(sx, sy, cell_px=cell_px * 1.85, seed=s_base ^ 0xA1B2, jitter=0.84)
            field = _normalize_in_mask(0.72 * fine_pebble + 0.28 * sub_pebble, sub_m)
            amp, clip_lim = 0.16, 0.22
        elif gen_name == "cloth":
            angle = float(p.get("flow_deg", 0.0))
            period = max(2.8, float(p.get("weave_period", 4.6)) * max(unit_512, 0.5))
            fold_w = float(p.get("fold_weight", 0.30))
            s_base = seed_from(seed_key, "cloth", s["name"], str(idx))
            rad = math.radians(angle)
            ca, sa = math.cos(rad), math.sin(rad)
            u_rot = sx * ca + sy * sa
            v_rot = -sx * sa + sy * ca
            warp_c = np.cos(2.0 * math.pi * u_rot / period)
            weft_c = np.cos(2.0 * math.pi * v_rot / period)
            twill_c = np.cos(2.0 * math.pi * (u_rot + v_rot) / (period * 1.5))
            slub = 0.78 + 0.22 * _value_noise(
                sx / (18.0 * max(unit_512, 0.5)),
                sy / (18.0 * max(unit_512, 0.5)),
                24, 24,
                s_base ^ 0x11,
            )
            weave = (0.38 * warp_c + 0.32 * weft_c + 0.30 * twill_c) * slub
            if fold_w > 0.0:
                folds = _fbm_aniso(
                    sx, sy, angle + 5.0,
                    scale_along=62.0 * max(unit_512, 0.5),
                    scale_across=24.0 * max(unit_512, 0.5),
                    seed=s_base ^ 0x4455,
                    warp_amp=8.0 * max(unit_512, 0.5),
                    warp_scale=44.0 * max(unit_512, 0.5),
                )
                combined = (1.0 - fold_w) * weave + fold_w * folds
            else:
                combined = weave
            field = _normalize_in_mask(combined, sub_m)
            amp, clip_lim = 0.12, 0.18
        elif gen_name == "rubber":
            cell_px = max(2.5, float(p.get("grain_size", 4.5)) * max(unit_1024, 0.35))
            s_base = seed_from(seed_key, "rubber", s["name"], str(idx))
            stipple = _voronoi_pebble(sx, sy, cell_px=cell_px, seed=s_base, jitter=0.90)
            tread_period = float(p.get("tread_period", 0.0))
            if tread_period > 0.0:
                rad = math.radians(float(p.get("flow_deg", 0.0)))
                coord = sx * math.cos(rad) + sy * math.sin(rad)
                tp = max(5.0, tread_period * max(unit_1024, 0.35))
                tread = np.cos(2.0 * math.pi * coord / tp)
                combined = 0.55 * stipple + 0.45 * np.tanh(tread * 1.6)
            else:
                combined = stipple
            field = _normalize_in_mask(combined, sub_m)
            amp, clip_lim = 0.16, 0.24
        elif gen_name == "wood":
            angle = float(p.get("flow_deg", 0.0))
            g_len = max(10.0, float(p.get("grain_length", 46.0)) * max(unit_512, 0.45))
            g_wid = max(2.2, float(p.get("grain_width", 4.2)) * max(unit_512, 0.45))
            warp = float(p.get("ring_warp", 5.0)) * max(unit_512, 0.45)
            s_base = seed_from(seed_key, "wood", s["name"], str(idx))
            fibres = _fbm_aniso(
                sx, sy, angle,
                scale_along=g_len,
                scale_across=g_wid,
                seed=s_base,
                warp_amp=warp,
                warp_scale=max(16.0, g_len * 0.9),
            )
            rad = math.radians(angle)
            across = -sx * math.sin(rad) + sy * math.cos(rad)
            rings = np.sin(2.0 * math.pi * (across + fibres * warp * 0.8) / max(6.0, g_wid * 3.8))
            field = _normalize_in_mask(0.68 * fibres + 0.32 * rings, sub_m)
            amp, clip_lim = 0.20, 0.28
        else:  # hide
            cell_px = max(2.8, float(p.get("scale_size", 9.0)) * max(unit_1024, 0.40))
            macro_w = float(p.get("mottle_weight", 0.18))
            s_base = seed_from(seed_key, "hide", s["name"], str(idx))
            coarse = _voronoi_pebble(sx, sy, cell_px=cell_px, seed=s_base, jitter=0.82)
            fine = _voronoi_pebble(sx, sy, cell_px=max(2.2, cell_px * 0.48), seed=s_base ^ 0x61A7, jitter=0.90)
            grain = 0.68 * coarse + 0.32 * fine
            if macro_w > 0.0:
                ms = max(12.0, cell_px * 3.5)
                mpu = max(4, int(round(w / ms)))
                mpv = max(4, int(round(h / ms)))
                mottle = _value_noise(sx / ms, sy / ms, mpu, mpv, s_base ^ 0x91D3)
                grain = (1.0 - macro_w) * grain + macro_w * (0.5 + 0.5 * mottle)
            field = _normalize_in_mask(grain, sub_m)
            amp, clip_lim = 0.18, 0.26

        out[y0:y1, x0:x1][sub_m] = np.clip(field[sub_m] * (amp * strength), -clip_lim, clip_lim)

    unpad_active = (unpadded_region_map == region_id) if unpadded_region_map is not None else active
    default_fade = float(GENERATORS[gen_name].params["edge_fade_px"].default)
    fade = _compute_edge_fade(active, unpad_active, shapes, default_fade, unit_1024)
    out = out * fade
    out[~active] = 0.0
    return out


def generate_fur_root_height(
    shapes: list[dict],
    region_map: np.ndarray,
    region_id: int,
    seed_key: str,
) -> np.ndarray:
    """Thin wrapper returning directional short-fur micro-height."""
    res = generate_material_micro_height("fur", shapes, region_map, region_id, seed_key)
    if res is None:
        return np.zeros(region_map.shape, dtype=np.float32)
    return res


def resolve_material(
    mat_name: str,
    spec_materials: dict[str, dict],
) -> tuple[MaterialGenerator, dict[str, Any]]:
    """Resolve a material name via spec_materials (or directly from GENERATORS)."""
    if mat_name in spec_materials:
        decl = spec_materials[mat_name]
        if not isinstance(decl, dict) or not isinstance(decl.get("generator"), str):
            raise ValueError(f"material '{mat_name}' must declare a string 'generator'")
        gen_name = decl["generator"]
        if gen_name not in GENERATORS:
            valid = ", ".join(sorted(GENERATORS))
            raise ValueError(f"material '{mat_name}': unknown generator '{gen_name}' (valid: {valid})")
        gen = GENERATORS[gen_name]
        params = validate_params(decl.get("params", {}), gen.params, f"material '{mat_name}'")
        if "shader" in decl:
            validate_params(decl["shader"], SHADER_PARAMS, f"material '{mat_name}' shader")
        return gen, params

    if mat_name in GENERATORS:
        gen = GENERATORS[mat_name]
        return gen, validate_params({}, gen.params, f"material '{mat_name}'")

    valid = ", ".join(sorted(set(GENERATORS) | set(spec_materials)))
    raise ValueError(f"unknown material '{mat_name}' (valid: {valid})")


def validate_shader_preset(raw: Any, context: str = "shader preset") -> dict[str, dict[str, float]]:
    """Validate an optional shader preset mapping generator names -> shader parameter overrides."""
    if raw is None:
        return {}
    if not isinstance(raw, dict):
        raise ValueError(f"{context}: must be a JSON object")
    table = raw.get("materials", raw) if "materials" in raw and isinstance(raw.get("materials"), dict) else raw
    out: dict[str, dict[str, float]] = {}
    for gname, entry in table.items():
        if gname not in GENERATORS:
            valid = ", ".join(sorted(GENERATORS))
            raise ValueError(f"{context}: unknown material generator '{gname}' (valid: {valid})")
        if not isinstance(entry, dict):
            raise ValueError(f"{context}['{gname}']: must be an object")
        sh_raw = entry.get("shader", entry)
        validated = validate_params(sh_raw, SHADER_PARAMS, f"{context}['{gname}']")
        out[gname] = {k: float(validated[k]) for k in sh_raw}
    return out


def resolve_shader_params(
    mat_name: str,
    spec_materials: dict[str, dict],
    region_shader: dict[str, Any] | None = None,
    context: str = "",
    shader_preset: dict[str, dict[str, float]] | None = None,
) -> dict[str, float]:
    """Resolve and validate shader parameters: generator default -> preset -> material shader -> region shader."""
    gen, _ = resolve_material(mat_name, spec_materials)
    merged: dict[str, Any] = dict(DEFAULT_SHADER_PROFILES[gen.name])
    if shader_preset and gen.name in shader_preset:
        for k, v in shader_preset[gen.name].items():
            merged[k] = v
    if mat_name in spec_materials:
        decl = spec_materials[mat_name]
        if "shader" in decl:
            mat_sh = validate_params(decl["shader"], SHADER_PARAMS, f"material '{mat_name}' shader")
            for k in decl["shader"]:
                merged[k] = mat_sh[k]
    if region_shader:
        ctx = f"{context} shader" if context else f"material '{mat_name}' region shader"
        reg_sh = validate_params(region_shader, SHADER_PARAMS, ctx)
        for k in region_shader:
            merged[k] = reg_sh[k]
    return {k: float(merged[k]) for k in SHADER_PARAMS}
