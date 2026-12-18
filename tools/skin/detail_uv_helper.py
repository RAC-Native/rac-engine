#!/usr/bin/env python3
"""General UV-island starter-polygon generator, wireframe plotter, and coverage/overlap checker.

Operates strictly on UV triangle geometry (never texture pixels) and contains no
game names, model names, or hashes. Game repositories provide a thin extractor
that exports a model's UV triangles per texture in the plain JSON format below
and calls this helper.

Input UV JSON format:
{
  "model": "optional_name",
  "textures": {
    "<texture_key>": {
      "base_size": [256, 256],
      "triangles": [
        [[u0, v0], [u1, v1], [u2, v2]],
        ...
      ]
    }
  }
}

Requires Python 3 with numpy and Pillow.
"""
from __future__ import annotations

import argparse
import json
import math
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Any

import numpy as np
from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from detail_mask import expand_shape_polygon, rasterise_texture, resolve_region_table


def _rasterise_uv_polygon(polygon: list[list[float]], width: int, height: int) -> np.ndarray:
    im = Image.new("L", (width, height), 0)
    dr = ImageDraw.Draw(im)
    pts = [(float(u) * width, float(v) * height) for u, v in polygon]
    if len(pts) >= 3:
        dr.polygon(pts, fill=1)
    return np.asarray(im, dtype=np.uint8) != 0


@dataclass(frozen=True)
class UvIsland:
    index: int
    triangle_indices: list[int]
    uv_area: float
    bbox: tuple[float, float, float, float]  # (umin, vmin, umax, vmax)
    centroid: tuple[float, float]
    starter_polygon: list[list[float]]


@dataclass(frozen=True)
class OverlapFinding:
    shape_a: str
    region_a: str
    shape_b: str
    region_b: str
    overlap_pixels: int
    overlap_uv_area: float
    nested: bool = False


@dataclass(frozen=True)
class CoverageReport:
    texture_key: str
    total_triangles: int
    covered_triangles: int
    uncovered_triangle_indices: list[int]
    uncovered_by_island: list[dict[str, Any]]
    overlaps: list[OverlapFinding]


def _tri_area(tri: list[list[float]]) -> float:
    (u0, v0), (u1, v1), (u2, v2) = tri
    return 0.5 * abs((u1 - u0) * (v2 - v0) - (u2 - u0) * (v1 - v0))


def _convex_hull(points: list[tuple[float, float]]) -> list[tuple[float, float]]:
    """Andrew's monotone chain 2D convex hull in CCW order."""
    pts = sorted(set(points))
    if len(pts) <= 2:
        return pts

    def cross(o: tuple[float, float], a: tuple[float, float], b: tuple[float, float]) -> float:
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])

    lower: list[tuple[float, float]] = []
    for p in pts:
        while len(lower) >= 2 and cross(lower[-2], lower[-1], p) <= 1e-12:
            lower.pop()
        lower.append(p)

    upper: list[tuple[float, float]] = []
    for p in reversed(pts):
        while len(upper) >= 2 and cross(upper[-2], upper[-1], p) <= 1e-12:
            upper.pop()
        upper.append(p)

    return lower[:-1] + upper[:-1]


def _point_seg_dist(
    p: tuple[float, float],
    a: tuple[float, float],
    b: tuple[float, float],
) -> float:
    dx, dy = b[0] - a[0], b[1] - a[1]
    l2 = dx * dx + dy * dy
    if l2 <= 1e-15:
        return math.hypot(p[0] - a[0], p[1] - a[1])
    t = max(0.0, min(1.0, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / l2))
    proj_x = a[0] + t * dx
    proj_y = a[1] + t * dy
    return math.hypot(p[0] - proj_x, p[1] - proj_y)


def _simplify_closed_polygon(
    pts: list[tuple[float, float]],
    tol: float,
    max_verts: int = 16,
) -> list[tuple[float, float]]:
    """Iteratively remove the least-significant vertex from a closed polygon."""
    cur = list(pts)
    if len(cur) <= 3:
        return cur
    while len(cur) > 3:
        n = len(cur)
        best_idx = -1
        best_err = float("inf")
        for i in range(n):
            err = _point_seg_dist(cur[i], cur[(i - 1) % n], cur[(i + 1) % n])
            if err < best_err:
                best_err = err
                best_idx = i
        if best_err <= tol or len(cur) > max_verts:
            cur.pop(best_idx)
        else:
            break
    return cur


def _pad_hull(
    pts: list[tuple[float, float]],
    pad: float,
) -> list[tuple[float, float]]:
    if pad <= 0.0 or len(pts) < 3:
        return pts
    cx = sum(p[0] for p in pts) / len(pts)
    cy = sum(p[1] for p in pts) / len(pts)
    out: list[tuple[float, float]] = []
    for x, y in pts:
        dx, dy = x - cx, y - cy
        d = math.hypot(dx, dy)
        if d > 1e-8:
            nx = min(1.0, max(0.0, x + dx / d * pad))
            ny = min(1.0, max(0.0, y + dy / d * pad))
        else:
            nx, ny = x, y
        out.append((nx, ny))
    return out


def _trace_outer_contour(binary_mask: np.ndarray) -> list[tuple[int, int]]:
    """Trace the longest outer 8-connected boundary loop of a binary mask."""
    padded = np.pad(binary_mask, 1, mode="constant", constant_values=False)
    interior = (
        padded[1:-1, 1:-1]
        & padded[:-2, 1:-1]
        & padded[2:, 1:-1]
        & padded[1:-1, :-2]
        & padded[1:-1, 2:]
    )
    boundary = binary_mask & ~interior
    ys, xs = np.where(boundary)
    if len(ys) == 0:
        return []

    # Moore-neighbor contour tracing starting from the top-most, left-most boundary pixel.
    bset = set(zip(xs.tolist(), ys.tolist()))
    start = min(bset, key=lambda p: (p[1], p[0]))
    nbrs = [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1)]

    loop: list[tuple[int, int]] = [start]
    cur = start
    backtrack_dir = 4  # entered from left -> search clockwise starting around top-left
    max_steps = len(bset) * 4 + 16
    for _ in range(max_steps):
        found = None
        for k in range(8):
            d = (backtrack_dir + 1 + k) % 8
            cand = (cur[0] + nbrs[d][0], cur[1] + nbrs[d][1])
            if cand in bset:
                found = (cand, d)
                break
        if found is None:
            break
        nxt, d = found
        if nxt == start and len(loop) >= 3:
            break
        loop.append(nxt)
        cur = nxt
        backtrack_dir = (d + 4) % 8
    return loop


def _island_contour_polygon(
    triangles: list[list[list[float]]],
    tids: list[int],
    pad_uv: float,
    simplify_tol: float,
    max_verts: int,
    res: int = 512,
) -> list[tuple[float, float]]:
    """Build a simplified non-convex outer contour polygon around an island's triangles."""
    im = Image.new("L", (res, res), 0)
    dr = ImageDraw.Draw(im)
    for ti in tids:
        pts = [(min(1.0, max(0.0, float(u))) * res, min(1.0, max(0.0, float(v))) * res) for u, v in triangles[ti]]
        dr.polygon(pts, fill=255)
    mask = np.asarray(im, dtype=np.uint8) > 0
    pad_px = max(1, int(round(pad_uv * res)))
    for _ in range(pad_px):
        p = np.pad(mask, 1, mode="constant", constant_values=False)
        mask = (
            p[1:-1, 1:-1]
            | p[:-2, 1:-1]
            | p[2:, 1:-1]
            | p[1:-1, :-2]
            | p[1:-1, 2:]
            | p[:-2, :-2]
            | p[:-2, 2:]
            | p[2:, :-2]
            | p[2:, 2:]
        )
    loop = _trace_outer_contour(mask)
    if len(loop) < 3:
        return []
    # Subsample dense pixel chains slightly before iterative vertex simplification.
    stride = max(1, len(loop) // 160)
    pts_uv = [((x + 0.5) / res, (y + 0.5) / res) for x, y in loop[::stride]]
    if len(pts_uv) < 3:
        pts_uv = [((x + 0.5) / res, (y + 0.5) / res) for x, y in loop]
    return _simplify_closed_polygon(pts_uv, tol=simplify_tol, max_verts=max_verts)


def find_uv_islands(
    triangles: list[list[list[float]]],
    weld_tol: float = 1e-3,
    simplify_tol: float = 0.004,
    hull_pad: float = 0.002,
    max_verts: int = 12,
    outline_mode: str = "hull",
) -> list[UvIsland]:
    """Group UV triangles sharing quantized vertices into connected UV islands.

    outline_mode:
      - 'hull': simplified convex hull (default)
      - 'contour': simplified non-convex outer contour (tracks concave islands accurately)
    """
    if outline_mode not in ("hull", "contour"):
        raise ValueError(f"unknown outline_mode '{outline_mode}' (expected 'hull' or 'contour')")
    n = len(triangles)
    if n == 0:
        return []

    parent = list(range(n))

    def find(x: int) -> int:
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x

    def union(a: int, b: int) -> None:
        ra, rb = find(a), find(b)
        if ra != rb:
            if ra < rb:
                parent[rb] = ra
            else:
                parent[ra] = rb

    inv_tol = 1.0 / max(weld_tol, 1e-7)
    vert_owner: dict[tuple[int, int], int] = {}
    for ti, tri in enumerate(triangles):
        for u, v in tri:
            key = (int(round(u * inv_tol)), int(round(v * inv_tol)))
            prev = vert_owner.get(key)
            if prev is None:
                vert_owner[key] = ti
            else:
                union(prev, ti)

    groups: dict[int, list[int]] = {}
    for ti in range(n):
        groups.setdefault(find(ti), []).append(ti)

    raw_islands: list[tuple[float, list[int]]] = []
    for tids in groups.values():
        area = sum(_tri_area(triangles[ti]) for ti in tids)
        raw_islands.append((area, tids))
    # Sort largest UV islands first for stable, human-friendly numbering.
    raw_islands.sort(key=lambda item: (-item[0], item[1][0]))

    islands: list[UvIsland] = []
    for idx, (area, tids) in enumerate(raw_islands):
        pts: list[tuple[float, float]] = []
        us: list[float] = []
        vs: list[float] = []
        for ti in tids:
            for u, v in triangles[ti]:
                cu = min(1.0, max(0.0, float(u)))
                cv = min(1.0, max(0.0, float(v)))
                pts.append((cu, cv))
                us.append(cu)
                vs.append(cv)

        umin, umax = min(us), max(us)
        vmin, vmax = min(vs), max(vs)
        outline: list[tuple[float, float]] = []
        if outline_mode == "contour":
            outline = _island_contour_polygon(
                triangles, tids, pad_uv=hull_pad, simplify_tol=simplify_tol, max_verts=max_verts
            )
        if len(outline) < 3:
            hull = _convex_hull(pts)
            if len(hull) < 3:
                # Degenerate sliver: fall back to a small padded axis-aligned rectangle.
                eps = max(hull_pad, 0.002)
                outline = [
                    (max(0.0, umin - eps), max(0.0, vmin - eps)),
                    (min(1.0, umax + eps), max(0.0, vmin - eps)),
                    (min(1.0, umax + eps), min(1.0, vmax + eps)),
                    (max(0.0, umin - eps), min(1.0, vmax + eps)),
                ]
            else:
                hull = _simplify_closed_polygon(hull, tol=simplify_tol, max_verts=max_verts)
                outline = _pad_hull(hull, hull_pad)

        starter = [[round(x, 3), round(y, 3)] for x, y in outline]
        cx = 0.5 * (umin + umax)
        cy = 0.5 * (vmin + vmax)
        islands.append(
            UvIsland(
                index=idx,
                triangle_indices=tids,
                uv_area=area,
                bbox=(round(umin, 4), round(vmin, 4), round(umax, 4), round(vmax, 4)),
                centroid=(round(cx, 4), round(cy, 4)),
                starter_polygon=starter,
            )
        )
    return islands


def _erode1(mask: np.ndarray) -> np.ndarray:
    p = np.pad(mask, 1, mode="constant", constant_values=False)
    return p[1:-1, 1:-1] & p[:-2, 1:-1] & p[2:, 1:-1] & p[1:-1, :-2] & p[1:-1, 2:]


def check_spec_coverage(
    tex_key: str,
    spec_tex_cfg: dict[str, Any],
    triangles: list[list[list[float]]],
    check_res: int = 512,
    weld_tol: float = 1e-3,
    min_tri_area: float = 1e-7,
) -> CoverageReport:
    """Check a texture spec for overlapping region shapes and uncovered UV triangles."""
    shapes = spec_tex_cfg.get("shapes", [])
    regions = spec_tex_cfg.get("regions", [])
    if regions:
        id_to_region, name_to_id = resolve_region_table(spec_tex_cfg)
    else:
        id_to_region, name_to_id = {}, {}

    def region_label(raw_reg: Any) -> str:
        if isinstance(raw_reg, str):
            return raw_reg
        if isinstance(raw_reg, int) and raw_reg in id_to_region:
            return str(id_to_region[raw_reg]["name"])
        return str(raw_reg)

    masks: list[tuple[str, str, np.ndarray]] = []
    union_mask = np.zeros((check_res, check_res), dtype=bool)
    for idx, sh in enumerate(shapes):
        sname = str(sh.get("name", f"shape_{idx}"))
        rname = region_label(sh.get("region", "?"))
        poly = [[u, v] for u, v in expand_shape_polygon(sh)]
        m = _rasterise_uv_polygon(poly, check_res, check_res)
        masks.append((sname, rname, m))
        if rname != "none" and sh.get("region") != 0:
            union_mask |= m
        else:
            union_mask &= ~m

    # Pairwise interior overlap check (eroded 1px so adjacent shapes sharing an exact edge do not false-positive).
    interiors = [_erode1(m) for _, _, m in masks]
    interior_counts = [int(np.count_nonzero(im)) for im in interiors]
    overlaps: list[OverlapFinding] = []
    inv_area = 1.0 / float(check_res * check_res)
    for i in range(len(masks)):
        na, ra, _ = masks[i]
        ia = interiors[i]
        for j in range(i + 1, len(masks)):
            nb, rb, _ = masks[j]
            ov = int(np.count_nonzero(ia & interiors[j]))
            if ov > 0:
                jb_count = max(1, interior_counts[j])
                # Later shape B almost wholly inside earlier shape A is an intentional layered sub-region.
                is_nested = (ov / float(jb_count)) >= 0.92
                overlaps.append(
                    OverlapFinding(
                        shape_a=na,
                        region_a=ra,
                        shape_b=nb,
                        region_b=rb,
                        overlap_pixels=ov,
                        overlap_uv_area=ov * inv_area,
                        nested=is_nested,
                    )
                )

    # Check UV triangle coverage against the unpadded union of all shapes.
    uncovered: list[int] = []
    valid_count = 0
    for ti, tri in enumerate(triangles):
        if _tri_area(tri) < min_tri_area:
            continue
        valid_count += 1
        (u0, v0), (u1, v1), (u2, v2) = tri
        cu = (u0 + u1 + u2) / 3.0
        cv = (v0 + v1 + v2) / 3.0
        # Sample centroid + 3 inset points toward the triangle vertices.
        probes = [
            (cu, cv),
            (0.75 * u0 + 0.25 * cu, 0.75 * v0 + 0.25 * cv),
            (0.75 * u1 + 0.25 * cu, 0.75 * v1 + 0.25 * cv),
            (0.75 * u2 + 0.25 * cu, 0.75 * v2 + 0.25 * cv),
        ]
        hits = 0
        for pu, pv in probes:
            px = min(check_res - 1, max(0, int(math.floor(pu * check_res))))
            py = min(check_res - 1, max(0, int(math.floor(pv * check_res))))
            if union_mask[py, px]:
                hits += 1
        if hits == 0:
            uncovered.append(ti)

    islands = find_uv_islands(triangles, weld_tol=weld_tol)
    uncovered_set = set(uncovered)
    uncovered_by_island: list[dict[str, Any]] = []
    for isl in islands:
        miss = [ti for ti in isl.triangle_indices if ti in uncovered_set]
        if miss:
            uncovered_by_island.append(
                {
                    "island": isl.index,
                    "uncovered_triangles": len(miss),
                    "island_triangles": len(isl.triangle_indices),
                    "bbox": list(isl.bbox),
                }
            )

    return CoverageReport(
        texture_key=tex_key,
        total_triangles=valid_count,
        covered_triangles=valid_count - len(uncovered),
        uncovered_triangle_indices=uncovered,
        uncovered_by_island=uncovered_by_island,
        overlaps=overlaps,
    )


def _island_palette(idx: int) -> tuple[int, int, int]:
    palette = [
        (230, 145, 70),
        (95, 195, 155),
        (115, 165, 240),
        (220, 115, 175),
        (210, 200, 90),
        (145, 130, 235),
        (110, 215, 225),
        (235, 120, 105),
    ]
    return palette[idx % len(palette)]


def render_wireframe_plot(
    triangles: list[list[list[float]]],
    islands: list[UvIsland],
    out_path: Path,
    size: int = 1024,
    spec_shapes: list[dict[str, Any]] | None = None,
    uncovered_indices: set[int] | None = None,
    title: str = "",
) -> Path:
    """Render a geometry-only UV wireframe + island plot PNG (never reads texture pixels)."""
    margin = 36
    img = Image.new("RGB", (size + margin * 2, size + margin * 2), (18, 20, 26))
    dr = ImageDraw.Draw(img)

    def to_px(u: float, v: float) -> tuple[float, float]:
        return (margin + u * size, margin + v * size)

    # Coordinate grid at 0.1 intervals with labels.
    for k in range(11):
        t = k / 10.0
        col = (52, 56, 68) if k in (0, 5, 10) else (32, 35, 44)
        x = margin + t * size
        y = margin + t * size
        dr.line([(x, margin), (x, margin + size)], fill=col, width=1)
        dr.line([(margin, y), (margin + size, y)], fill=col, width=1)
        dr.text((x - 10, 10), f"{t:.1f}", fill=(165, 170, 185))
        dr.text((4, y - 6), f"{t:.1f}", fill=(165, 170, 185))

    if title:
        dr.text((margin, size + margin + 10), title, fill=(220, 225, 235))

    tri_to_island: dict[int, int] = {}
    for isl in islands:
        for ti in isl.triangle_indices:
            tri_to_island[ti] = isl.index

    uncov = uncovered_indices or set()
    for ti, tri in enumerate(triangles):
        pts = [to_px(u, v) for u, v in tri]
        if ti in uncov:
            col = (245, 70, 70)
        else:
            col = _island_palette(tri_to_island.get(ti, 0))
        dr.line([pts[0], pts[1], pts[2], pts[0]], fill=col, width=1)

    # Starter hull outlines (dim white) and island index labels.
    for isl in islands:
        if len(isl.starter_polygon) >= 3:
            ppts = [to_px(u, v) for u, v in isl.starter_polygon]
            dr.line(ppts + [ppts[0]], fill=(180, 185, 195), width=1)
        cx, cy = to_px(*isl.centroid)
        lbl = f"#{isl.index} ({len(isl.triangle_indices)}t)"
        dr.rectangle([(cx - 2, cy - 2), (cx + len(lbl) * 6 + 4, cy + 12)], fill=(14, 16, 22))
        dr.text((cx + 1, cy), lbl, fill=(250, 250, 250))

    # Optional spec region shapes overlay in bright green.
    if spec_shapes:
        for sh in spec_shapes:
            poly = expand_shape_polygon(sh)
            if len(poly) >= 3:
                ppts = [to_px(u, v) for u, v in poly]
                dr.line(ppts + [ppts[0]], fill=(85, 240, 120), width=2)
                us = [p[0] for p in poly]
                vs = [p[1] for p in poly]
                sx, sy = to_px(sum(us) / len(us), sum(vs) / len(vs))
                dr.text((sx, sy + 12), str(sh.get("name", "")), fill=(120, 250, 150))

    out_path.parent.mkdir(parents=True, exist_ok=True)
    img.save(out_path)
    return out_path


def _region_palette(rid: int) -> tuple[int, int, int]:
    palette = [
        (80, 80, 90),     # 0 none
        (255, 165, 45),   # 1 orange
        (65, 200, 255),   # 2 cyan
        (195, 110, 65),   # 3 leather brown/ochre
        (235, 240, 255),  # 4 bright steel/white
        (245, 95, 165),   # 5 pink/magenta
        (90, 245, 120),   # 6 green
        (170, 95, 245),   # 7 purple
        (250, 235, 70),   # 8 yellow
        (255, 115, 85),   # 9 coral
        (140, 255, 215),  # 10 mint
        (70, 145, 255),   # 11 cobalt
        (225, 185, 255),  # 12 lavender
    ]
    return palette[rid % len(palette)]


def render_alignment_plot(
    tex_path: Path,
    spec_tex_cfg: dict[str, Any],
    triangles: list[list[list[float]]],
    out_path: Path,
    size: int = 1024,
    uncovered_indices: set[int] | None = None,
    title: str = "",
) -> Path:
    """Render a local-only side-by-side mask alignment diagnostic over a user-supplied texture.

    Left panel: nearest-upscaled texture + subtle UV wireframe + crisp unpadded region borders
                + red highlights on uncovered UV triangles.
    Right panel: texture tinted by rasterised region IDs + region borders + drawn features
                 + shape name labels and region colour legend.
    """
    margin = 36
    legend_h = 44
    gap = 24
    total_w = size * 2 + margin * 2 + gap
    total_h = size + margin * 2 + legend_h

    with Image.open(tex_path) as src_im:
        tex_rgb = src_im.convert("RGB").resize((size, size), Image.Resampling.NEAREST)

    # Rasterise the exact region map via detail_mask at output size.
    tmp_cfg = dict(spec_tex_cfg)
    tmp_cfg["base_size"] = [size, size]
    tmp_cfg["scale"] = 1
    region_map, unpadded_map, _, by_id, _ = rasterise_texture(tmp_cfg, scale=1)

    # Compute crisp 2-pixel border mask of unpadded region transitions.
    pad_u = np.pad(unpadded_map, 1, mode="edge")
    border_1 = (
        (pad_u[:-2, 1:-1] != unpadded_map)
        | (pad_u[2:, 1:-1] != unpadded_map)
        | (pad_u[1:-1, :-2] != unpadded_map)
        | (pad_u[1:-1, 2:] != unpadded_map)
    )
    # Border colour comes from the non-zero region on this pixel (or max neighbor).
    border_rid = np.where(
        unpadded_map != 0,
        unpadded_map,
        np.maximum(np.maximum(pad_u[:-2, 1:-1], pad_u[2:, 1:-1]), np.maximum(pad_u[1:-1, :-2], pad_u[1:-1, 2:])),
    )

    tex_arr = np.asarray(tex_rgb, dtype=np.float32)
    lut = np.zeros((256, 3), dtype=np.float32)
    for rid in range(256):
        lut[rid] = _region_palette(rid)

    # Right panel: blend 42% region tint over texture where region_map > 0 (unpadded stronger than pad).
    tint_rgb = lut[region_map]
    alpha = np.where(unpadded_map != 0, 0.42, np.where(region_map != 0, 0.18, 0.0))[..., None]
    right_arr = np.clip(tex_arr * (1.0 - alpha) + tint_rgb * alpha, 0.0, 255.0).astype(np.uint8)

    # Left panel: crisp original texture + dark/bright region boundary outline.
    left_arr = tex_arr.astype(np.uint8).copy()
    by_y, by_x = np.where(border_1)
    if len(by_y) > 0:
        bcol = lut[border_rid[by_y, by_x]].astype(np.uint8)
        left_arr[by_y, by_x] = bcol
        right_arr[by_y, by_x] = bcol

    canvas = Image.new("RGB", (total_w, total_h), (18, 20, 26))
    x_left = margin
    x_right = margin + size + gap
    y_top = margin
    canvas.paste(Image.fromarray(left_arr, mode="RGB"), (x_left, y_top))
    canvas.paste(Image.fromarray(right_arr, mode="RGB"), (x_right, y_top))
    dr = ImageDraw.Draw(canvas)

    # Draw coordinate ticks & faint 0.1 grid on both panels.
    for x0 in (x_left, x_right):
        for k in range(11):
            t = k / 10.0
            gx = x0 + t * size
            gy = y_top + t * size
            dr.line([(gx, y_top - 4), (gx, y_top)], fill=(180, 185, 200), width=1)
            dr.line([(x0 - 4, gy), (x0, gy)], fill=(180, 185, 200), width=1)
            dr.text((gx - 10, 10), f"{t:.1f}", fill=(175, 180, 195))
            if x0 == x_left:
                dr.text((4, gy - 6), f"{t:.1f}", fill=(175, 180, 195))
        dr.rectangle([(x0, y_top), (x0 + size - 1, y_top + size - 1)], outline=(90, 95, 110), width=1)

    # Left panel: subtle UV wireframe + bright red uncovered triangles.
    uncov = uncovered_indices or set()
    for ti, tri in enumerate(triangles):
        pts = [(x_left + u * size, y_top + v * size) for u, v in tri]
        if ti in uncov:
            dr.polygon(pts, outline=(255, 45, 45), fill=None)
            dr.line([pts[0], pts[1], pts[2], pts[0]], fill=(255, 50, 50), width=2)
        else:
            dr.line([pts[0], pts[1], pts[2], pts[0]], fill=(255, 255, 255), width=1)

    # Re-stamp colored region borders on left panel so they stay visible above UV wireframe.
    left_crop = np.asarray(canvas.crop((x_left, y_top, x_left + size, y_top + size)), dtype=np.uint8).copy()
    if len(by_y) > 0:
        bcol = lut[border_rid[by_y, by_x]].astype(np.uint8)
        left_crop[by_y, by_x] = bcol
    canvas.paste(Image.fromarray(left_crop, mode="RGB"), (x_left, y_top))

    # Right panel: drawn features preview (yellow lines/dots) + shape names.
    for feat in spec_tex_cfg.get("features", []):
        fcol = (255, 245, 90)
        if "points" in feat and isinstance(feat["points"], list) and len(feat["points"]) >= 2:
            fpts = [(x_right + p[0] * size, y_top + p[1] * size) for p in feat["points"]]
            dr.line(fpts, fill=fcol, width=2)
        if "positions" in feat and isinstance(feat["positions"], list):
            r_px = max(3.0, float(feat.get("radius", 0.008)) * size)
            for p in feat["positions"]:
                cx, cy = x_right + p[0] * size, y_top + p[1] * size
                dr.ellipse([(cx - r_px, cy - r_px), (cx + r_px, cy + r_px)], outline=fcol, width=2)
        if "pos" in feat and isinstance(feat["pos"], (list, tuple)):
            r_px = max(3.0, float(feat.get("radius", 0.012)) * size)
            cx, cy = x_right + feat["pos"][0] * size, y_top + feat["pos"][1] * size
            dr.ellipse([(cx - r_px, cy - r_px), (cx + r_px, cy + r_px)], outline=fcol, width=2)
        if "center" in feat and isinstance(feat["center"], (list, tuple)):
            cx, cy = x_right + feat["center"][0] * size, y_top + feat["center"][1] * size
            if "radii" in feat:
                rx, ry = float(feat["radii"][0]) * size, float(feat["radii"][1]) * size
            else:
                rx = ry = float(feat.get("radius", 0.02)) * size
            dr.ellipse([(cx - rx, cy - ry), (cx + rx, cy + ry)], outline=fcol, width=2)
        if "rect" in feat and isinstance(feat["rect"], (list, tuple)) and len(feat["rect"]) == 4:
            u0, v0, u1, v1 = feat["rect"]
            dr.rectangle(
                [(x_right + u0 * size, y_top + v0 * size), (x_right + u1 * size, y_top + v1 * size)],
                outline=fcol,
                width=2,
            )

    for sh in spec_tex_cfg.get("shapes", []):
        poly = expand_shape_polygon(sh)
        if len(poly) >= 3:
            us = [p[0] for p in poly]
            vs = [p[1] for p in poly]
            sx = x_right + (sum(us) / len(us)) * size
            sy = y_top + (sum(vs) / len(vs)) * size
            lbl = str(sh.get("name", ""))
            if lbl:
                bx = max(x_right + 2, min(x_right + size - len(lbl) * 6 - 6, sx - len(lbl) * 3))
                by = max(y_top + 2, min(y_top + size - 14, sy - 6))
                dr.rectangle([(bx - 2, by - 1), (bx + len(lbl) * 6 + 2, by + 11)], fill=(12, 14, 18))
                dr.text((bx, by), lbl, fill=(245, 248, 255))

    # Bottom title + region colour legend.
    ly = y_top + size + 10
    if title:
        dr.text((margin, ly), title, fill=(225, 230, 240))
    lx = margin
    ly2 = ly + 18
    for rid in sorted(by_id):
        if rid == 0:
            continue
        col = _region_palette(rid)
        rname = by_id[rid]["name"]
        dr.rectangle([(lx, ly2), (lx + 12, ly2 + 12)], fill=col, outline=(230, 230, 235))
        txt = f"{rid}:{rname}"
        dr.text((lx + 16, ly2), txt, fill=(225, 230, 240))
        lx += 24 + len(txt) * 6
        if lx > total_w - 140:
            lx = margin
            ly2 += 16

    out_path.parent.mkdir(parents=True, exist_ok=True)
    canvas.save(out_path)
    return out_path


def format_starter_shapes_json(islands: list[UvIsland], min_triangles: int = 1) -> str:
    """Format simplified UV island starter polygons as an authoring aid."""
    shapes = []
    for isl in islands:
        if len(isl.triangle_indices) < min_triangles:
            continue
        shapes.append(
            {
                "name": f"island_{isl.index}",
                "region": "TODO_region",
                "comment": (
                    f"{len(isl.triangle_indices)} tris, area={isl.uv_area:.4f}, "
                    f"bbox={list(isl.bbox)}"
                ),
                "polygon": isl.starter_polygon,
            }
        )
    return json.dumps(shapes, indent=2)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(
        description="UV island starter-polygon helper, wireframe plotter, and spec coverage/overlap checker (geometry only)."
    )
    ap.add_argument("--uv", required=True, type=Path, help="Input UV triangles JSON file")
    ap.add_argument("--tex", default=None, help="Only inspect one texture key from the UV JSON")
    ap.add_argument("--out-plots", type=Path, default=None, help="Directory to write geometry-only wireframe PNG plots")
    ap.add_argument("--plot-size", type=int, default=1024, help="Wireframe plot size in pixels (default 1024)")
    ap.add_argument("--print-starters", action="store_true", help="Print simplified starter polygon JSON per texture")
    ap.add_argument("--check-spec", type=Path, default=None, help="Detail-layer JSON spec to check for overlaps and uncovered triangles")
    ap.add_argument("--check-res", type=int, default=512, help="Rasterisation resolution for coverage/overlap check (default 512)")
    ap.add_argument("--weld-tol", type=float, default=1e-3, help="UV vertex weld tolerance for island grouping")
    ap.add_argument("--simplify-tol", type=float, default=0.004, help="Polygon simplification tolerance in UV units")
    ap.add_argument("--max-verts", type=int, default=12, help="Maximum vertices per starter polygon (default 12)")
    ap.add_argument(
        "--outline-mode",
        choices=("hull", "contour"),
        default="hull",
        help="Starter polygon outline mode: convex 'hull' (default) or non-convex 'contour'",
    )
    ap.add_argument(
        "--dump-dir",
        type=Path,
        default=None,
        help="Optional local directory of <hash>.png textures for local-only alignment plots (requires --out-inspect and --check-spec)",
    )
    ap.add_argument(
        "--out-inspect",
        type=Path,
        default=None,
        help="Optional local directory to write side-by-side texture/mask alignment inspection PNGs",
    )
    ap.add_argument(
        "--allow-nested",
        action="store_true",
        help="With --strict, allow nested sub-region overlaps (later shape >=92%% inside an earlier shape)",
    )
    ap.add_argument("--strict", action="store_true", help="Exit with code 1 if any overlap or uncovered triangle is found")
    args = ap.parse_args(argv)

    uv_doc = json.loads(args.uv.read_text(encoding="utf-8"))
    textures = uv_doc.get("textures", {})
    if not isinstance(textures, dict) or not textures:
        raise SystemExit(f"no 'textures' entries found in {args.uv}")

    spec_textures: dict[str, Any] = {}
    if args.check_spec is not None:
        spec_doc = json.loads(args.check_spec.read_text(encoding="utf-8"))
        spec_textures = spec_doc.get("textures", {})

    had_issues = False
    for key, tinfo in textures.items():
        if args.tex is not None and key != args.tex:
            continue
        tris = tinfo.get("triangles", [])
        base_size = tinfo.get("base_size", [0, 0])
        islands = find_uv_islands(
            tris,
            weld_tol=args.weld_tol,
            simplify_tol=args.simplify_tol,
            max_verts=args.max_verts,
            outline_mode=args.outline_mode,
        )
        print(f"Texture {key} (base_size={base_size}, {len(tris)} triangles, {len(islands)} UV islands):")
        for isl in islands:
            print(
                f"  island #{isl.index:2d}: {len(isl.triangle_indices):4d} tris  "
                f"area={isl.uv_area:.4f}  bbox={list(isl.bbox)}  verts={len(isl.starter_polygon)}"
            )
        if args.print_starters:
            print("# Starter polygons (authoring aid: simplify by hand before committing):")
            print(format_starter_shapes_json(islands))

        spec_cfg = spec_textures.get(key)
        uncov_set: set[int] = set()
        if spec_cfg is not None:
            rep = check_spec_coverage(key, spec_cfg, tris, check_res=args.check_res, weld_tol=args.weld_tol)
            uncov_set = set(rep.uncovered_triangle_indices)
            nested_n = sum(1 for ov in rep.overlaps if ov.nested)
            partial_n = len(rep.overlaps) - nested_n
            print(
                f"  Spec check for {key}: covered {rep.covered_triangles}/{rep.total_triangles} triangles, "
                f"{len(rep.uncovered_triangle_indices)} uncovered, "
                f"{len(rep.overlaps)} shape overlap(s) ({partial_n} partial, {nested_n} nested)"
            )
            for ov in rep.overlaps:
                if not (args.allow_nested and ov.nested):
                    had_issues = True
                kind = "nested" if ov.nested else "partial"
                print(
                    f"    OVERLAP [{kind}]: '{ov.shape_a}' ({ov.region_a}) <-> '{ov.shape_b}' ({ov.region_b}): "
                    f"{ov.overlap_pixels} px (UV area {ov.overlap_uv_area:.5f})"
                )
            for grp in rep.uncovered_by_island:
                had_issues = True
                print(
                    f"    UNCOVERED: island #{grp['island']} missing "
                    f"{grp['uncovered_triangles']}/{grp['island_triangles']} tris at bbox={grp['bbox']}"
                )

        if args.out_plots is not None:
            plot_path = args.out_plots / f"uv_{key}.png"
            render_wireframe_plot(
                tris,
                islands,
                plot_path,
                size=args.plot_size,
                spec_shapes=spec_cfg.get("shapes") if spec_cfg else None,
                uncovered_indices=uncov_set,
                title=f"{uv_doc.get('model', '')} tex={key} ({len(tris)} tris, {len(islands)} islands)".strip(),
            )
            print(f"  wrote wireframe plot: {plot_path}")

        if args.out_inspect is not None and args.dump_dir is not None and spec_cfg is not None:
            tex_file = args.dump_dir / f"{key}.png"
            if tex_file.is_file():
                insp_path = args.out_inspect / f"inspect_{spec_cfg.get('label', key)}_{key}.png"
                render_alignment_plot(
                    tex_file,
                    spec_cfg,
                    tris,
                    insp_path,
                    size=args.plot_size,
                    uncovered_indices=uncov_set,
                    title=(
                        f"{spec_cfg.get('label', key)} ({key}) — "
                        f"{rep.covered_triangles}/{rep.total_triangles} tris covered, "
                        f"{len(uncov_set)} uncovered"
                    ),
                )
                print(f"  wrote alignment plot: {insp_path}")
            else:
                print(f"  [inspect] texture not found in dump dir: {tex_file}")

    return 1 if (args.strict and had_issues) else 0


if __name__ == "__main__":
    raise SystemExit(main())
