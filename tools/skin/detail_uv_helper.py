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

from detail_mask import resolve_region_table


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


def find_uv_islands(
    triangles: list[list[list[float]]],
    weld_tol: float = 1e-3,
    simplify_tol: float = 0.004,
    hull_pad: float = 0.002,
    max_verts: int = 12,
) -> list[UvIsland]:
    """Group UV triangles sharing quantized vertices into connected UV islands."""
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
        hull = _convex_hull(pts)
        if len(hull) < 3:
            # Degenerate sliver: fall back to a small padded axis-aligned rectangle.
            eps = max(hull_pad, 0.002)
            hull = [
                (max(0.0, umin - eps), max(0.0, vmin - eps)),
                (min(1.0, umax + eps), max(0.0, vmin - eps)),
                (min(1.0, umax + eps), min(1.0, vmax + eps)),
                (max(0.0, umin - eps), min(1.0, vmax + eps)),
            ]
        else:
            hull = _simplify_closed_polygon(hull, tol=simplify_tol, max_verts=max_verts)
            hull = _pad_hull(hull, hull_pad)

        starter = [[round(x, 3), round(y, 3)] for x, y in hull]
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
        m = _rasterise_uv_polygon(sh["polygon"], check_res, check_res)
        masks.append((sname, rname, m))
        union_mask |= m

    # Pairwise interior overlap check (eroded 1px so adjacent shapes sharing an exact edge do not false-positive).
    interiors = [_erode1(m) for _, _, m in masks]
    overlaps: list[OverlapFinding] = []
    inv_area = 1.0 / float(check_res * check_res)
    for i in range(len(masks)):
        na, ra, _ = masks[i]
        ia = interiors[i]
        for j in range(i + 1, len(masks)):
            nb, rb, _ = masks[j]
            ov = int(np.count_nonzero(ia & interiors[j]))
            if ov > 0:
                overlaps.append(
                    OverlapFinding(
                        shape_a=na,
                        region_a=ra,
                        shape_b=nb,
                        region_b=rb,
                        overlap_pixels=ov,
                        overlap_uv_area=ov * inv_area,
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
            poly = sh.get("polygon", [])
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
            print(
                f"  Spec check for {key}: covered {rep.covered_triangles}/{rep.total_triangles} triangles, "
                f"{len(rep.uncovered_triangle_indices)} uncovered, {len(rep.overlaps)} shape overlap(s)"
            )
            for ov in rep.overlaps:
                had_issues = True
                print(
                    f"    OVERLAP: '{ov.shape_a}' ({ov.region_a}) <-> '{ov.shape_b}' ({ov.region_b}): "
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

    return 1 if (args.strict and had_issues) else 0


if __name__ == "__main__":
    raise SystemExit(main())
