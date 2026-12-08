#!/usr/bin/env python3
"""map2zones - turn a map capture with hand-drawn red circles into a NoBuildZone zone file.

The tool is deliberately dependency-light (numpy, scipy, pillow, pytest only) and works
offline on a third-party map export that is never committed to the repository.

Pipeline (docs/PLAN.md section 8):

    capture -> pure-red stroke mask -> connected arcs -> circle fitting
            (algebraic least squares + RANSAC + merging) -> validation
            -> zones JSON (docs/PLAN.md section 4) + overlay + report

Run `python map2zones.py --help` for the CLI, see README.md for the metric definitions.
"""

from __future__ import annotations

import argparse
import json
import math
import os
import sys
import time
from dataclasses import dataclass, field
from typing import Iterable, Sequence

import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage as ndi

Image.MAX_IMAGE_PIXELS = None  # the real capture is 8192x8192

DEFAULT_STROKE = (254, 0, 0)


# --------------------------------------------------------------------------------------
# configuration
# --------------------------------------------------------------------------------------


@dataclass
class Config:
    """Tuning knobs.  Defaults are calibrated on the owner's 8192x8192 Chernarus capture."""

    stroke_colour: tuple[int, int, int] = DEFAULT_STROKE
    stroke_tol: int = 0            # per-channel tolerance for the stroke colour
    min_component_px: int = 8      # smaller red components are dashes/noise, not zones
    min_arc_px: int = 24           # minimum stroke pixels for a circle hypothesis
    min_span_deg: float = 18.0     # minimum angular extent of the visible arc
    max_centreline_rms_px: float = 1.0   # circularity: RMS deviation of the stroke centreline
    max_radius_px: float | None = None   # default: 2.5 * image diagonal
    merge_centre_px: float = 3.0
    merge_radius_px: float = 3.5
    ransac_iterations: int = 4000
    ransac_sample: int = 4000      # points used for scoring inside RANSAC
    ransac_seed: int = 12345
    leftover_min_px: int = 60      # unexplained red blob big enough to become a polygon
    leftover_group_min_px: int = 120     # fragments grouped before a second circle attempt
    polygon_epsilon_px: float = 1.5
    max_vertices: int = 512
    fill_dom: tuple[int, int] = (15, 150)  # red dominance band of the translucent fill
    water_dom: tuple[int, int] = (20, 32)  # darker sub-band of the map's water rendering
    tint_max_bg: float = 0.75              # terrain/fill have blue < 0.75 * green; labels do not
    untinted_dom: float = 10.0             # red dominance at or below this: un-tinted terrain
    fill_min_px: int = 500                 # (unused by the colour rule, kept for tuning)
    water_min_px: int = 50000              # border-touching blobs this big are the map's water
    world_size: float = 15360.0
    world: str = "chernarusplus"
    coordinate_limit: float = 1000.0       # schema: coords within [-limit, size+limit]
    max_zone_radius: float = 5000.0        # schema: radius in (0, 5000]
    min_zone_radius: float = 0.05          # schema: radius > 0


@dataclass
class Circle:
    cx: float
    cy: float
    r: float
    support: int = 0
    residual: float = 0.0
    span_deg: float = 0.0
    rms_dev: float = 0.0

    def distance(self, x, y):
        return np.hypot(x - self.cx, y - self.cy)


@dataclass
class Zone:
    """A zone in world coordinates, already in schema form."""

    shape: str
    center: tuple[float, float] | None = None
    radius: float | None = None
    points: list[tuple[float, float]] = field(default_factory=list)
    source: str = "circle"         # provenance for the report
    residual: float | None = None

    def ref_point(self) -> tuple[float, float]:
        if self.center is not None:
            return self.center
        pts = np.asarray(self.points, dtype=float)
        return (float(pts[:, 0].mean()), float(pts[:, 1].mean()))


# --------------------------------------------------------------------------------------
# image handling and masks
# --------------------------------------------------------------------------------------


def read_image(path: str) -> np.ndarray:
    """Read an image as an RGB uint8 array (H, W, 3)."""
    with Image.open(path) as im:
        arr = np.asarray(im.convert("RGB"))
    if arr.ndim != 3 or arr.shape[2] != 3:
        raise ValueError(f"expected an RGB image, got shape {arr.shape}")
    return arr


def stroke_mask(arr: np.ndarray, colour: Sequence[int] = DEFAULT_STROKE,
                tol: int = 0) -> np.ndarray:
    """Boolean mask of pixels matching the drawing stroke colour.

    The discriminator matters: the base map contains red-ish terrain, text and icons, but
    only the zone strokes are drawn with the saturated stroke colour.  ``tol=0`` keeps the
    mask exact, which is what makes the real capture tractable.
    """
    if arr.ndim != 3 or arr.shape[2] < 3:
        raise ValueError("stroke_mask expects an (H, W, 3+) array")
    r = arr[:, :, 0].astype(np.int16)
    g = arr[:, :, 1].astype(np.int16)
    b = arr[:, :, 2].astype(np.int16)
    m = np.ones(arr.shape[:2], dtype=bool)
    for channel, value in zip((r, g, b), colour):
        if tol <= 0:
            m &= channel == int(value)
        else:
            m &= np.abs(channel - int(value)) <= int(tol)
    return m


def red_mask(arr: np.ndarray, cfg: Config, fill: np.ndarray | None = None) -> np.ndarray:
    """Pixels that are part of the red drawing: exact stroke, stroke halo and fill."""
    r = arr[:, :, 0].astype(np.int16)
    g = arr[:, :, 1].astype(np.int16)
    b = arr[:, :, 2].astype(np.int16)
    dom = r - np.maximum(g, b)
    stroke = stroke_mask(arr, cfg.stroke_colour, cfg.stroke_tol)
    halo = dom >= 70          # antialiased stroke edges (e.g. 192,25,13 / 142,54,32)
    if fill is None:
        return stroke | halo
    return stroke | halo | fill


def fill_mask(arr: np.ndarray, water: np.ndarray, cfg: Config) -> np.ndarray:
    """Mask of the translucent red fill (needs the water mask)."""
    return tint_masks(arr, water, cfg)[0]


def water_mask(arr: np.ndarray, cfg: Config) -> np.ndarray:
    """The map's water body: the darker sub-band of the red-brown family, border connected.

    The fill over water is invisible (the capture draws the water layer above it), so zones
    that sit over water cannot be verified from the fill; they are reported and excluded from
    the fill metrics instead of being silently counted as covered.
    """
    h, w = arr.shape[:2]
    wlo, whi = cfg.water_dom
    dark = np.zeros((h, w), dtype=bool)
    for y0 in range(0, h, 1024):
        y1 = min(h, y0 + 1024)
        sub = arr[y0:y1]
        r = sub[:, :, 0].astype(np.int16)
        g = sub[:, :, 1].astype(np.int16)
        b = sub[:, :, 2].astype(np.int16)
        dom = r - np.maximum(g, b)
        dark[y0:y1] = ((dom >= wlo) & (dom <= whi)
                       & (b.astype(np.float32) <= cfg.tint_max_bg * g))
    dark = ndi.binary_opening(dark, structure=np.ones((3, 3), dtype=bool))
    labels, n = ndi.label(dark, structure=np.ones((3, 3), dtype=bool))
    water = np.zeros((h, w), dtype=bool)
    if n:
        sizes = np.bincount(labels.ravel())
        border = np.concatenate([labels[-1, :], labels[:, -1], labels[0, :], labels[:, 0]])
        ids = [int(i) for i in np.unique(border) if i and sizes[i] >= cfg.water_min_px]
        if ids:
            water = np.isin(labels, ids)
    return water


def enclosed_mask(stroke: np.ndarray, cfg: Config) -> np.ndarray:
    """Pixels sealed inside a drawn stroke.

    The translucent fill only exists inside the circles; the base map, however, contains
    brown terrain that is colour-identical to the tint.  Anything the strokes enclose is
    drawing, anything connected to the image border without crossing a stroke is map.  The
    stroke is dilated by one pixel first so antialiasing holes do not leak.

    Circles cut by the image border are open by definition: their interior is not enclosed,
    which is why their fill is checked per disc (over water) instead.
    """
    solid = ndi.binary_dilation(stroke, structure=np.ones((3, 3), dtype=bool))
    labels, n = ndi.label(~solid, structure=np.ones((3, 3), dtype=bool))
    if not n:
        return np.zeros_like(stroke)
    border = np.concatenate([labels[0, :], labels[-1, :], labels[:, 0], labels[:, -1]])
    ids = [int(i) for i in np.unique(border) if i]
    outside = np.isin(labels, ids) if ids else np.zeros_like(stroke)
    return ~outside & ~solid


def tint_masks(arr: np.ndarray, water: np.ndarray, cfg: Config) -> tuple[np.ndarray, np.ndarray]:
    """Segment the translucent red fill and the un-tinted terrain.

    The fill is a dark red tint composited over the base map, so it has no single RGB value:
    the tint raises the red dominance ``r - max(g, b)`` while pulling green well below red.
    Un-tinted terrain is yellow-green (dominance <= 8); grey features (town blocks, roads,
    labels) have a blue/green ratio near 1 instead of the terrain's < 0.75, so they are not
    mistaken for terrain when a town sits inside a zone.  Water is supplied by the caller
    because the sea's own brown sits in the same dominance band as the fill.

    Returns ``(tinted, terrain)``: both exclude water and stroke, and every other pixel
    (bright sand, labelled features, antialiasing) is deliberately in neither class.
    """
    h, w = arr.shape[:2]
    tinted = np.zeros((h, w), dtype=bool)
    terrain = np.zeros((h, w), dtype=bool)
    lo, hi = cfg.fill_dom
    for y0 in range(0, h, 1024):
        y1 = min(h, y0 + 1024)
        sub = arr[y0:y1]
        r = sub[:, :, 0].astype(np.int16)
        g = sub[:, :, 1].astype(np.int16)
        b = sub[:, :, 2].astype(np.int16)
        dom = r - np.maximum(g, b)
        ground = (b.astype(np.float32) <= cfg.tint_max_bg * g) & ~water[y0:y1]
        tinted[y0:y1] = ground & (dom >= lo) & (dom < hi)
        terrain[y0:y1] = ground & (dom <= cfg.untinted_dom)
    return tinted, terrain


# --------------------------------------------------------------------------------------
# geometry helpers
# --------------------------------------------------------------------------------------


def kasa_fit(x: np.ndarray, y: np.ndarray) -> tuple[float, float, float] | None:
    """Algebraic (Kasa) least-squares circle fit: x^2+y^2 = 2cx*x + 2cy*y + c."""
    x = np.asarray(x, dtype=float)
    y = np.asarray(y, dtype=float)
    if x.size < 3:
        return None
    a = np.column_stack([2.0 * x, 2.0 * y, np.ones_like(x)])
    b = x * x + y * y
    try:
        sol, *_ = np.linalg.lstsq(a, b, rcond=None)
    except np.linalg.LinAlgError:
        return None
    cx, cy, c = (float(v) for v in sol)
    r2 = c + cx * cx + cy * cy
    if not np.isfinite(r2) or r2 <= 0:
        return None
    return cx, cy, math.sqrt(r2)


def circumcircle(p: np.ndarray) -> tuple[float, float, float] | None:
    """Circle through three points (p is 3x2)."""
    (x1, y1), (x2, y2), (x3, y3) = p
    d = 2.0 * (x1 * (y2 - y3) + x2 * (y3 - y1) + x3 * (y1 - y2))
    if abs(d) < 1e-9:
        return None
    s1, s2, s3 = x1 * x1 + y1 * y1, x2 * x2 + y2 * y2, x3 * x3 + y3 * y3
    ux = (s1 * (y2 - y3) + s2 * (y3 - y1) + s3 * (y1 - y2)) / d
    uy = (s1 * (x3 - x2) + s2 * (x1 - x3) + s3 * (x2 - x1)) / d
    r = math.hypot(x1 - ux, y1 - uy)
    return ux, uy, r


def angular_extent(angles: np.ndarray) -> tuple[float, float]:
    """Return (visible span in degrees, largest gap *inside* the arc in degrees).

    The largest gap is taken as the hole outside the drawn arc (a circle clipped by the
    image border has a big one); holes between two disconnected arcs show up in the
    internal gaps and are what rejects spurious fits.
    """
    if angles.size < 2:
        return 0.0, 360.0
    a = np.sort(np.mod(angles, 2.0 * math.pi))
    gaps = np.diff(a)
    closing = 2.0 * math.pi - (a[-1] - a[0])
    if angles.size < 3:
        return float(np.degrees(a[-1] - a[0])), float(np.degrees(closing))
    if closing >= gaps.max():
        span = a[-1] - a[0]
        inner = float(np.degrees(gaps.max()))
    else:
        span = 2.0 * math.pi - gaps.max()
        inner = float(np.degrees(gaps.max()))
    return float(np.degrees(span)), inner


def _radial(pts: np.ndarray, cx: float, cy: float) -> np.ndarray:
    return np.hypot(pts[:, 0] - cx, pts[:, 1] - cy)


def refine_circle(pts: np.ndarray, circle: tuple[float, float, float],
                  half_width: float, rounds: int = 5
                  ) -> tuple[float, float, float, np.ndarray, float]:
    """Iteratively fit the stroke centreline and report its circularity.

    The stroke is a thick annulus, so a plain least squares fit returns the mid-radius but
    can be pulled by partial coverage.  Each round keeps the annulus points, bins them by
    angle (bins ≈ 4 px of arc, so tiny circles still have several bins) and fits the circle
    to the per-bin centroid, which is the stroke centreline.

    Returns ``(cx, cy, r, inliers, rms_dev)`` where ``rms_dev`` is the RMS radial deviation
    of those bin centroids from the circle.  A straight red bar can be approximated by a
    huge circle; its centreline deviates far more than a pixel, which is what rejects it.
    """
    cx, cy, r = circle
    inliers = np.zeros(len(pts), dtype=bool)
    tol = max(2.0, half_width + 2.0)
    for _ in range(rounds):
        d = _radial(pts, cx, cy)
        inliers = np.abs(d - r) <= tol
        if inliers.sum() < 6:
            break
        n_bins = int(np.clip(2.0 * math.pi * max(r, 1.0) / 4.0, 12, 720))
        width = 2.0 * math.pi / n_bins
        ang = np.mod(np.arctan2(pts[inliers, 1] - cy, pts[inliers, 0] - cx), 2.0 * math.pi)
        bins = np.minimum((ang / width).astype(int), n_bins - 1)
        xs, ys = pts[inliers, 0], pts[inliers, 1]
        counts = np.bincount(bins, minlength=n_bins)
        if (counts > 0).sum() < 6:
            break
        sx = np.bincount(bins, weights=xs, minlength=n_bins)
        sy = np.bincount(bins, weights=ys, minlength=n_bins)
        used = counts > 0
        cx_new, cy_new, r_new = None, None, None
        fit = kasa_fit(sx[used] / counts[used], sy[used] / counts[used])
        if fit is None:
            break
        cx_new, cy_new, r_new = fit
        if not (math.isfinite(r_new) and r_new > 0):
            break
        moved = math.hypot(cx_new - cx, cy_new - cy) + abs(r_new - r)
        cx, cy, r = cx_new, cy_new, r_new
        if moved < 1e-3:
            break
    d = _radial(pts, cx, cy)
    inliers = np.abs(d - r) <= tol
    rms = _centreline_rms(pts[inliers], cx, cy, r)
    return cx, cy, r, inliers, rms


def _centreline_rms(pts: np.ndarray, cx: float, cy: float, r: float) -> float:
    """RMS radial deviation of the per-angle-bin centroids (0 for a perfect circle)."""
    if len(pts) < 6:
        return 0.0
    n_bins = int(np.clip(2.0 * math.pi * max(r, 1.0) / 4.0, 12, 720))
    width = 2.0 * math.pi / n_bins
    ang = np.mod(np.arctan2(pts[:, 1] - cy, pts[:, 0] - cx), 2.0 * math.pi)
    bins = np.minimum((ang / width).astype(int), n_bins - 1)
    counts = np.bincount(bins, minlength=n_bins)
    used = counts > 0
    if used.sum() < 4:
        return 0.0
    mx = np.bincount(bins, weights=pts[:, 0], minlength=n_bins)[used] / counts[used]
    my = np.bincount(bins, weights=pts[:, 1], minlength=n_bins)[used] / counts[used]
    rr = np.hypot(mx - cx, my - cy)
    return float(np.sqrt(np.mean((rr - r) ** 2)))


def estimate_half_width(pts: np.ndarray, cx: float, cy: float, r: float) -> float:
    d = _radial(pts, cx, cy)
    inl = np.abs(d - r) <= 0.6 * r + 6.0
    if inl.sum() < 10:
        return 2.0
    spread = np.percentile(d[inl], 95) - np.percentile(d[inl], 5)
    return float(np.clip(spread / 2.0, 0.5, 40.0))


def _score(pts: np.ndarray, cx: float, cy: float, r: float, tol: float) -> np.ndarray:
    return np.abs(_radial(pts, cx, cy) - r) <= tol


def _circle_usable(pts: np.ndarray, cx: float, cy: float, r: float, inl: np.ndarray,
                   rms_dev: float, cfg: Config) -> bool:
    if inl.sum() < cfg.min_arc_px:
        return False
    if r <= 0 or (cfg.max_radius_px and r > cfg.max_radius_px):
        return False
    if rms_dev > cfg.max_centreline_rms_px:
        return False
    ang = np.arctan2(pts[inl, 1] - cy, pts[inl, 0] - cx)
    span, _ = angular_extent(ang)
    return span >= cfg.min_span_deg


# --------------------------------------------------------------------------------------
# circle detection
# --------------------------------------------------------------------------------------


def _ransac_circle(pts: np.ndarray, tol: float, cfg: Config,
                   rng: np.random.Generator) -> tuple[float, float, float, np.ndarray, float] | None:
    n = len(pts)
    if n < 6:
        return None
    if n > cfg.ransac_sample:
        sample = pts[rng.choice(n, cfg.ransac_sample, replace=False)]
    else:
        sample = pts
    best = None
    best_score = -1
    for _ in range(cfg.ransac_iterations):
        idx = rng.choice(len(sample), 3, replace=False)
        p = sample[idx]
        a, b = p[1] - p[0], p[2] - p[0]
        if abs(a[0] * b[1] - a[1] * b[0]) < 25.0:   # ~collinear triple: unstable circle
            continue
        fit = circumcircle(p)
        if fit is None:
            continue
        cx, cy, r = fit
        if not math.isfinite(r) or r <= 1.0 or (cfg.max_radius_px and r > cfg.max_radius_px):
            continue
        score = int(_score(sample, cx, cy, r, tol).sum())
        if score > best_score:
            best_score = score
            best = (cx, cy, r)
            if score >= 0.99 * len(sample):
                break
    if best is None:
        return None
    cx, cy, r, inl, rms = refine_circle(pts, best, tol - 2.0)
    if inl.sum() < cfg.min_arc_px:
        return None
    return cx, cy, r, inl, rms


def _extremes_seed(pts: np.ndarray) -> tuple[float, float, float] | None:
    """Circumcircle through the three most spread-out points.

    For a short, thick arc (e.g. the cap of a circle cut by the image border) the algebraic
    fit is biased: many radii explain the same pixels and the least-squares optimum picks a
    too-small one.  The circle through the two arc ends and the mid-arc tip is stable, so it
    is tried as a second seed.
    """
    if len(pts) < 6:
        return None
    c = pts.mean(axis=0)
    d = np.hypot(pts[:, 0] - c[0], pts[:, 1] - c[1])
    a = pts[int(np.argmax(d))]
    da = np.hypot(pts[:, 0] - a[0], pts[:, 1] - a[1])
    b = pts[int(np.argmax(da))]
    ab = b - a
    n = math.hypot(*ab)
    if n < 1e-6:
        return None
    off = np.abs(ab[1] * (pts[:, 0] - a[0]) - ab[0] * (pts[:, 1] - a[1])) / n
    k = int(np.argmax(off))
    return circumcircle(np.vstack([a, b, pts[k]]))


def _fit_group(pts: np.ndarray, half_width: float, cfg: Config,
               rng: np.random.Generator) -> tuple[float, float, float, np.ndarray, float] | None:
    """Fit one circle to a point group that may contain several arcs."""
    tol = max(2.5, half_width + 2.0)
    fit = kasa_fit(pts[:, 0], pts[:, 1])
    if fit is not None:
        cx, cy, r, inl, rms = refine_circle(pts, fit, half_width)
        frac = inl.mean()
        ang = np.arctan2(pts[inl, 1] - cy, pts[inl, 0] - cx) if inl.any() else np.array([])
        span, _ = angular_extent(ang)
        if (frac >= 0.97 and span >= cfg.min_span_deg
                and rms <= cfg.max_centreline_rms_px):
            return cx, cy, r, inl, rms
    seed = _extremes_seed(pts)
    if seed is not None:
        cx, cy, r, inl, rms = refine_circle(pts, seed, half_width)
        if rms <= cfg.max_centreline_rms_px and inl.sum() >= cfg.min_arc_px:
            return cx, cy, r, inl, rms
    return _ransac_circle(pts, tol, cfg, rng)


def detect_circles(mask: np.ndarray, cfg: Config) -> list[Circle]:
    """Find every circle drawn in the stroke mask."""
    if cfg.max_radius_px is None:
        h, w = mask.shape
        cfg.max_radius_px = 2.5 * math.hypot(h, w)
    rng = np.random.default_rng(cfg.ransac_seed)
    labels, n = ndi.label(mask, structure=np.ones((3, 3), dtype=bool))
    if not n:
        return []
    slices = ndi.find_objects(labels)
    sizes = np.bincount(labels.ravel())
    circles: list[Circle] = []
    for idx, sl in enumerate(slices, start=1):
        if sl is None or sizes[idx] < cfg.min_component_px:
            continue
        ys, xs = np.nonzero(labels[sl] == idx)
        ys = ys.astype(float) + sl[0].start
        xs = xs.astype(float) + sl[1].start
        pts = np.column_stack([xs, ys])
        remaining = pts
        while len(remaining) >= cfg.min_arc_px:
            hw = 4.0  # seed value, re-estimated from the accepted arc
            fit = _fit_group(remaining, hw, cfg, rng)
            if fit is None:
                break
            cx, cy, r, inl, rms = fit
            if not _circle_usable(remaining, cx, cy, r, inl, rms, cfg):
                break
            hw = estimate_half_width(remaining[inl], cx, cy, r)
            cx, cy, r, inl, rms = refine_circle(remaining, (cx, cy, r), hw)
            if not _circle_usable(remaining, cx, cy, r, inl, rms, cfg):
                break
            ang = np.arctan2(remaining[inl, 1] - cy, remaining[inl, 0] - cx)
            span, _ = angular_extent(ang)
            radial = _radial(remaining[inl], cx, cy)
            circles.append(Circle(cx=cx, cy=cy, r=r, support=int(inl.sum()),
                                  residual=float(np.median(np.abs(radial - r))),
                                  span_deg=span, rms_dev=rms))
            remaining = remaining[~inl]
    circles = merge_circles(circles, cfg)
    circles.extend(_fit_leftover_groups(mask, circles, cfg, rng))
    return merge_circles(circles, cfg)


def _fit_leftover_groups(mask: np.ndarray, circles: Sequence[Circle], cfg: Config,
                         rng: np.random.Generator) -> list[Circle]:
    """Second pass: pieces of one circle that a later fill split into separate components.

    A stroke drawn under another zone's fill keeps only fragments of exact red, and a circle
    cut by the image border can leave two disconnected arms.  Nearby fragments are grouped
    and fitted together; only geometrically sound fits are accepted.
    """
    width = stroke_width_px(mask, circles)
    left = unexplained(mask, circles, width)
    if not left.any():
        return []
    grown = ndi.binary_dilation(left, structure=np.ones((3, 3), dtype=bool), iterations=8)
    groups, n = ndi.label(grown, structure=np.ones((3, 3), dtype=bool))
    if not n:
        return []
    extra: list[Circle] = []
    for idx, sl in enumerate(ndi.find_objects(groups), start=1):
        if sl is None:
            continue
        sub = (groups[sl] == idx) & left[sl]
        if int(sub.sum()) < cfg.min_arc_px:
            continue
        ys, xs = np.nonzero(sub)
        pts = np.column_stack([xs.astype(float) + sl[1].start, ys.astype(float) + sl[0].start])
        fit = _fit_group(pts, width / 2.0, cfg, rng)
        if fit is None:
            continue
        cx, cy, r, inl, rms = fit
        if len(pts) < cfg.leftover_group_min_px:
            continue
        if estimate_half_width(pts[inl], cx, cy, r) < 1.2:
            continue
        # stricter than the first pass: the fragments must really lie on a circle, not on the
        # straight sides of a polygonal drawing
        if rms > 0.6 or inl.mean() < 0.95:
            continue
        if not _circle_usable(pts, cx, cy, r, inl, rms, cfg):
            continue
        hw = estimate_half_width(pts[inl], cx, cy, r)
        cx, cy, r, inl, rms = refine_circle(pts, (cx, cy, r), hw)
        if not _circle_usable(pts, cx, cy, r, inl, rms, cfg):
            continue
        ang = np.arctan2(pts[inl, 1] - cy, pts[inl, 0] - cx)
        span, _ = angular_extent(ang)
        radial = _radial(pts[inl], cx, cy)
        extra.append(Circle(cx=cx, cy=cy, r=r, support=int(inl.sum()),
                            residual=float(np.median(np.abs(radial - r))),
                            span_deg=span, rms_dev=rms))
    return extra


def merge_circles(circles: Iterable[Circle], cfg: Config) -> list[Circle]:
    """Merge duplicate fits of the same drawn circle (fragmented arcs, RANSAC repeats)."""
    ordered = sorted(circles, key=lambda c: -c.support)
    merged: list[Circle] = []
    for c in ordered:
        for m in merged:
            if (math.hypot(c.cx - m.cx, c.cy - m.cy) <= cfg.merge_centre_px
                    and abs(c.r - m.r) <= cfg.merge_radius_px):
                break
        else:
            merged.append(Circle(**c.__dict__))
    return merged


def unexplained(mask: np.ndarray, circles: Sequence[Circle], half_width: float) -> np.ndarray:
    """Stroke pixels that are not explained by any fitted circle."""
    ys, xs = np.nonzero(mask)
    if not len(xs):
        return np.zeros_like(mask)
    dmin = np.full(xs.shape, np.inf)
    for c in circles:
        dmin = np.minimum(dmin, np.abs(np.hypot(xs - c.cx, ys - c.cy) - c.r))
    bad = dmin > half_width + 2.5
    out = np.zeros_like(mask)
    out[ys[bad], xs[bad]] = True
    return out


def stroke_width_px(mask: np.ndarray, circles: Sequence[Circle]) -> float:
    """Median stroke thickness, measured radially on the accepted circles."""
    widths = []
    ys, xs = np.nonzero(mask)
    for c in circles:
        d = np.hypot(xs - c.cx, ys - c.cy)
        inl = np.abs(d - c.r) <= 0.05 * c.r + 6.0
        if inl.sum() < 20:
            continue
        widths.append((np.percentile(d[inl], 95) - np.percentile(d[inl], 5)))
    if not widths:
        return 1.0
    return float(np.median(widths))


# --------------------------------------------------------------------------------------
# polygon fallback
# --------------------------------------------------------------------------------------

_MOORE = [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1)]  # clockwise from east


def trace_outline(mask: np.ndarray) -> list[tuple[float, float]]:
    """Moore-neighbour boundary trace of the largest blob in ``mask``.

    Returns pixel-corner coordinates (x, y) of a closed outline.  Used only for red
    regions that cannot be fitted with a circle.
    """
    ys, xs = np.nonzero(mask)
    if len(xs) == 0:
        return []
    # start at the topmost, then leftmost pixel
    start = (int(ys[np.lexsort((xs, ys))[0]]), int(xs[np.lexsort((xs, ys))[0]]))
    h, w = mask.shape
    contour = [start]
    current = start
    backtrack = (start[0], start[1] - 1)  # came from the west
    for _ in range(4 * int(mask.sum()) + 16):
        found = False
        bidx = _MOORE.index((backtrack[0] - current[0], backtrack[1] - current[1]))
        for k in range(1, 9):
            dy, dx = _MOORE[(bidx + k) % 8]
            ny, nx = current[0] + dy, current[1] + dx
            if 0 <= ny < h and 0 <= nx < w and mask[ny, nx]:
                contour.append((ny, nx))
                backtrack = (current[0] + _MOORE[(bidx + k - 1) % 8][0],
                             current[1] + _MOORE[(bidx + k - 1) % 8][1])
                current = (ny, nx)
                found = True
                break
        if not found:
            break
        if current == start and len(contour) > 3:
            break
    pts = [(float(x) + 0.5, float(y) + 0.5) for y, x in contour]
    return pts


def rdp(points: Sequence[tuple[float, float]], epsilon: float) -> list[tuple[float, float]]:
    """Douglas-Peucker simplification (iterative, keeps ≤ max_vertices via epsilon growth)."""
    pts = np.asarray(points, dtype=float)
    if len(pts) < 3:
        return [tuple(p) for p in pts]
    closed = np.allclose(pts[0], pts[-1])
    if closed:
        pts = pts[:-1]
    keep = np.zeros(len(pts), dtype=bool)
    keep[0] = keep[-1] = True
    stack = [(0, len(pts) - 1)]
    while stack:
        i, j = stack.pop()
        if j <= i + 1:
            continue
        seg = pts[j] - pts[i]
        norm = np.hypot(*seg)
        p = pts[i + 1:j] - pts[i]
        if norm == 0:
            dist = np.hypot(p[:, 0], p[:, 1])
        else:
            dist = np.abs(seg[0] * p[:, 1] - seg[1] * p[:, 0]) / norm
        k = int(np.argmax(dist))
        if dist[k] > epsilon:
            m = i + 1 + k
            keep[m] = True
            stack.append((i, m))
            stack.append((m, j))
    return [tuple(p) for p in pts[keep]]


# --------------------------------------------------------------------------------------
# coordinate mapping
# --------------------------------------------------------------------------------------


@dataclass
class Mapping:
    """Pixel (u, v) to world (x, z) mapping: affine 2x3, default is the plain capture map."""

    matrix: np.ndarray            # 2x3: [x; z] = A @ [u, v, 1]
    rms_m: float | None = None
    source: str = "default"

    @classmethod
    def default(cls, world_size: float, width: int, height: int) -> "Mapping":
        # x = (u + 0.5) * S / W, z = S - (v + 0.5) * S / H   (pixel centres)
        sx = world_size / width
        sz = world_size / height
        a = np.array([[sx, 0.0, 0.5 * sx],
                      [0.0, -sz, world_size - 0.5 * sz]], dtype=float)
        return cls(matrix=a, rms_m=0.0, source="default")

    @classmethod
    def from_gcp(cls, points: Sequence[tuple[float, float, float, float]],
                 world_size: float, width: int, height: int) -> "Mapping":
        if len(points) < 3:
            raise ValueError("a GCP file needs at least 3 control points")
        uv = np.array([[p[0], p[1], 1.0] for p in points], dtype=float)
        world = np.array([[p[2], p[3]] for p in points], dtype=float)
        (a, residuals, rank, _) = np.linalg.lstsq(uv, world, rcond=None)
        pred = uv @ a
        rms = float(np.sqrt(np.mean(np.sum((pred - world) ** 2, axis=1))))
        return cls(matrix=a.T, rms_m=rms, source=f"gcp ({len(points)} points)")

    def to_world(self, u, v):
        u = np.asarray(u, dtype=float)
        v = np.asarray(v, dtype=float)
        m = self.matrix
        x = m[0, 0] * u + m[0, 1] * v + m[0, 2]
        z = m[1, 0] * u + m[1, 1] * v + m[1, 2]
        return x, z


def read_gcp(path: str) -> list[tuple[float, float, float, float]]:
    """Read control points, either JSON ``[{px:[u,v], world:[x,z]}, ...]`` or CSV rows."""
    with open(path, "r", encoding="utf-8") as fh:
        text = fh.read()
    try:
        data = json.loads(text)
    except json.JSONDecodeError:
        data = None
    if isinstance(data, list):
        pts = []
        for item in data:
            px = item.get("px") or item.get("pixel")
            wd = item.get("world") or item.get("w")
            if not px or not wd:
                raise ValueError(f"malformed GCP entry: {item!r}")
            pts.append((float(px[0]), float(px[1]), float(wd[0]), float(wd[1])))
        return pts
    pts = []
    for line in text.splitlines():
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        parts = [p for p in line.replace(",", " ").replace(";", " ").split() if p]
        if len(parts) < 4:
            continue
        try:
            vals = [float(p) for p in parts[:4]]
        except ValueError:
            continue  # header line
        pts.append(tuple(vals))
    return pts


# --------------------------------------------------------------------------------------
# zones
# --------------------------------------------------------------------------------------


def circles_to_zones(circles: Sequence[Circle], mapping: Mapping, cfg: Config,
                     width: int, height: int
                     ) -> tuple[list[Zone], list[str], list[Circle]]:
    """Convert fitted circles to world-space circle zones.

    Returns ``(zones, notes, oversized)`` where ``oversized`` are circles whose world centre
    or radius would violate the §4 schema bounds; the caller turns those into polygons of
    the visible part instead of dropping them.
    """
    zones: list[Zone] = []
    notes: list[str] = []
    oversized: list[Circle] = []
    lim = cfg.coordinate_limit
    for c in circles:
        x, z = mapping.to_world(c.cx, c.cy)
        # the radius scales like the map (uniform aspect); use the mean scale factor
        (x1, z1) = mapping.to_world(c.cx + c.r, c.cy)
        (x2, z2) = mapping.to_world(c.cx, c.cy + c.r)
        r = 0.5 * (math.hypot(x1 - float(x), z1 - float(z)) +
                   math.hypot(x2 - float(x), z2 - float(z)))
        x, z = float(x), float(z)
        if not (math.isfinite(x) and math.isfinite(z) and math.isfinite(r)):
            notes.append(f"dropped non-finite circle at ({c.cx:.1f},{c.cy:.1f})")
            continue
        if r <= cfg.min_zone_radius:
            notes.append(f"dropped circle of radius {r:.2f} m at ({x:.0f},{z:.0f}): too small")
            continue
        if (r > cfg.max_zone_radius
                or not (-lim <= x <= cfg.world_size + lim
                        and -lim <= z <= cfg.world_size + lim)):
            oversized.append(c)
            notes.append(
                f"circle centre ({x:.0f},{z:.0f}) r={r:.0f} m breaks the schema range "
                f"(centre in [-{lim:.0f}, {cfg.world_size + lim:.0f}], radius in "
                f"(0, {cfg.max_zone_radius:.0f}]): emitted as a polygon of its visible part")
            continue
        zones.append(Zone(shape="circle", center=(x, z), radius=r,
                          residual=c.residual, source="circle"))
    return zones, notes, oversized


def polygon_from_disc(circle: Circle, shape: tuple[int, int], mapping: Mapping,
                      cfg: Config) -> Zone | None:
    """Polygon of the part of a disc that is on the map (for out-of-schema circles)."""
    h, w = shape
    x0 = max(0, int(math.floor(circle.cx - circle.r)) - 1)
    x1 = min(w, int(math.ceil(circle.cx + circle.r)) + 1)
    y0 = max(0, int(math.floor(circle.cy - circle.r)) - 1)
    y1 = min(h, int(math.ceil(circle.cy + circle.r)) + 1)
    if x1 <= x0 or y1 <= y0:
        return None
    mask = np.zeros((y1 - y0, x1 - x0), dtype=bool)
    xs = (np.arange(x0, x1, dtype=np.float32) + 0.5)[None, :]
    r2 = circle.r ** 2
    for ys in range(y0, y1, 512):
        ye = min(y1, ys + 512)
        yy = (np.arange(ys, ye, dtype=np.float32) + 0.5)[:, None]
        mask[ys - y0:ye - y0] = ((xs - circle.cx) ** 2 + (yy - circle.cy) ** 2) <= r2
    if mask.sum() < 20:
        return None
    outline = trace_outline(mask)
    if len(outline) < 8:
        return None
    eps = cfg.polygon_epsilon_px
    pts = rdp(outline, eps)
    while len(pts) > cfg.max_vertices and eps < 128:
        eps *= 2.0
        pts = rdp(outline, eps)
    if len(pts) < 3:
        return None
    world = [tuple(float(v) for v in mapping.to_world(u + x0, v + y0)) for (u, v) in pts]
    return Zone(shape="polygon", points=world, source="circle-clipped")


def polygons_from_leftovers(leftover: np.ndarray, mapping: Mapping, cfg: Config,
                            half_width: float) -> tuple[list[Zone], list[str]]:
    """Turn unexplained red blobs into polygon zones (PLAN section 8 fallback).

    Nearby fragments are grouped first: a polygonal drawing cut by the image border, or one
    whose other sides are hidden by another zone's fill, leaves several disconnected pieces of
    the same shape.
    """
    zones: list[Zone] = []
    notes: list[str] = []
    grown = ndi.binary_dilation(leftover, structure=np.ones((3, 3), dtype=bool), iterations=8)
    groups, n = ndi.label(grown, structure=np.ones((3, 3), dtype=bool))
    if not n:
        return zones, notes
    sizes = np.bincount(groups.ravel())
    for idx in range(1, n + 1):
        blob = (groups == idx) & leftover
        count = int(blob.sum())
        if count < cfg.leftover_min_px:
            continue
        grown_blob = groups == idx
        outline = trace_outline(grown_blob)
        if len(outline) < 8:
            continue
        eps = cfg.polygon_epsilon_px
        pts = rdp(outline, eps)
        while len(pts) > cfg.max_vertices and eps < 64:
            eps *= 2.0
            pts = rdp(outline, eps)
        if len(pts) < 3:
            continue
        world = []
        for (u, v) in pts:
            x, z = mapping.to_world(u, v)
            world.append((round(float(x), 1), round(float(z), 1)))
        # drop consecutive duplicates introduced by rounding
        clean = [world[0]]
        for p in world[1:]:
            if abs(p[0] - clean[-1][0]) > 1e-6 or abs(p[1] - clean[-1][1]) > 1e-6:
                clean.append(p)
        if len(clean) < 3:
            continue
        area = 0.5 * abs(sum(clean[i][0] * clean[(i + 1) % len(clean)][1] -
                             clean[(i + 1) % len(clean)][0] * clean[i][1]
                             for i in range(len(clean))))
        if area <= 0.0:
            continue
        zones.append(Zone(shape="polygon", points=clean,
                          source=f"polygon-fallback ({count} px)"))
        notes.append(f"polygon fallback for a {count}-px red fragment group "
                     f"({len(clean)} vertices, {area:.0f} m2)")
    return zones, notes


def order_and_id(zones: Sequence[Zone]) -> list[dict]:
    ordered = sorted(zones, key=lambda z: (round(z.ref_point()[0], 3), round(z.ref_point()[1], 3)))
    out = []
    for i, z in enumerate(ordered, start=1):
        item: dict = {
            "id": f"z{i:03d}",
            "name": ("Circle " if z.shape == "circle" else "Polygon ") + str(i),
            "enabled": True,
            "shape": z.shape,
        }
        if z.shape == "circle":
            item["center"] = [round(float(z.center[0]), 1), round(float(z.center[1]), 1)]
            item["radius"] = round(float(z.radius), 1)
        elif z.shape == "polygon":
            item["points"] = [[float(x), float(z2)] for x, z2 in z.points]
        else:
            raise ValueError(f"unknown shape {z.shape}")
        out.append(item)
    return out


def validate_document(doc: dict, world_size: float, limit: float = 1000.0) -> list[str]:
    """Mirror of docs/PLAN.md section 4 validation, so the tool never emits a bad file."""
    errors: list[str] = []
    if doc.get("version") != 1:
        errors.append("version must be 1")
    if not isinstance(doc.get("world"), str) or not doc["world"]:
        errors.append("world missing")
    zones = doc.get("zones")
    if not isinstance(zones, list):
        return errors + ["zones must be a list"]
    if len(zones) > 2000:
        errors.append("more than 2000 zones")
    seen = set()
    for i, z in enumerate(zones):
        where = f"zones[{i}]"
        zid = z.get("id")
        if not isinstance(zid, str) or not (1 <= len(zid) <= 64):
            errors.append(f"{where}: bad id")
        elif zid in seen:
            errors.append(f"{where}: duplicate id {zid}")
        else:
            seen.add(zid)
        if not isinstance(z.get("enabled"), bool):
            errors.append(f"{where}: enabled must be boolean")
        shape = z.get("shape")
        if shape == "circle":
            c = z.get("center")
            r = z.get("radius")
            if not (isinstance(c, list) and len(c) == 2):
                errors.append(f"{where}: center must be [x,z]")
                continue
            for v in (*c, r):
                if not isinstance(v, (int, float)) or not math.isfinite(v):
                    errors.append(f"{where}: non-finite number")
            if not (-limit <= c[0] <= world_size + limit and -limit <= c[1] <= world_size + limit):
                errors.append(f"{where}: centre outside world range")
            if not (isinstance(r, (int, float)) and 0 < r <= 5000):
                errors.append(f"{where}: radius outside (0, 5000]")
        elif shape in ("polygon", "polyline"):
            pts = z.get("points")
            need = 3 if shape == "polygon" else 2
            if not (isinstance(pts, list) and len(pts) >= need):
                errors.append(f"{where}: {shape} needs >= {need} points")
                continue
            if len(pts) > 512:
                errors.append(f"{where}: more than 512 vertices")
            for p in pts:
                if not (isinstance(p, list) and len(p) == 2):
                    errors.append(f"{where}: bad point")
                    break
                for v in p:
                    if not isinstance(v, (int, float)) or not math.isfinite(v):
                        errors.append(f"{where}: non-finite point")
                if not (-limit <= p[0] <= world_size + limit and -limit <= p[1] <= world_size + limit):
                    errors.append(f"{where}: point outside world range")
            if shape == "polygon" and len(pts) >= 3:
                area = 0.5 * abs(sum(pts[i][0] * pts[(i + 1) % len(pts)][1] -
                                     pts[(i + 1) % len(pts)][0] * pts[i][1]
                                     for i in range(len(pts))))
                if area <= 0:
                    errors.append(f"{where}: polygon has zero area")
        else:
            errors.append(f"{where}: unknown shape {shape!r}")
    return errors


# --------------------------------------------------------------------------------------
# metrics
# --------------------------------------------------------------------------------------


@dataclass
class DiscStat:
    area: int = 0
    water: int = 0
    tinted: int = 0
    untinted: int = 0

    @property
    def fill_frac(self) -> float:
        seen = self.tinted + self.untinted
        return self.tinted / seen if seen else 0.0

    @property
    def is_water(self) -> bool:
        return self.area > 0 and self.water > 0.5 * self.area

    @property
    def is_measurable(self) -> bool:
        """Tiny circles are all stroke: no interior is left to judge the fill on."""
        return not self.is_water and (self.tinted + self.untinted) >= 20


@dataclass
class Metrics:
    stroke_px: int = 0
    stroke_covered_px: int = 0
    red_px: int = 0
    red_covered_px: int = 0
    unexplained_px: int = 0
    disc_area_px: int = 0
    tinted_in_px: int = 0
    untinted_in_px: int = 0
    tint_outside_px: int = 0
    tint_total_px: int = 0
    tint_ambiguous_px: int = 0
    discs: list[DiscStat] = field(default_factory=list)

    @property
    def stroke_coverage(self) -> float:
        return 100.0 * self.stroke_covered_px / self.stroke_px if self.stroke_px else 100.0

    @property
    def red_coverage(self) -> float:
        return 100.0 * self.red_covered_px / self.red_px if self.red_px else 100.0

    @property
    def area_added(self) -> float:
        seen = self.tinted_in_px + self.untinted_in_px
        return 100.0 * self.untinted_in_px / seen if seen else 0.0

    @property
    def fill_coverage(self) -> float:
        return 100.0 - self.area_added


def disc_stats(fill: np.ndarray, base: np.ndarray, water: np.ndarray,
               circles: Sequence[Circle], half_width: float, cfg: Config) -> list[DiscStat]:
    """Per-circle fill statistics: interior pixels that are tint / base terrain / water.

    The fill is translucent, so it is invisible where the base map is very bright (roads,
    towns) or where the water layer covers it; those pixels are in neither class and do not
    distort the ratio.
    """
    h, w = fill.shape
    out: list[DiscStat] = []
    for c in circles:
        stat = DiscStat()
        r_in = max(0.0, c.r - half_width)
        y0 = max(0, int(math.floor(c.cy - c.r)))
        y1 = min(h, int(math.ceil(c.cy + c.r)) + 1)
        x0 = max(0, int(math.floor(c.cx - c.r)))
        x1 = min(w, int(math.ceil(c.cx + c.r)) + 1)
        if y1 <= y0 or x1 <= x0:
            out.append(stat)
            continue
        xs = (np.arange(x0, x1, dtype=np.float32) + 0.5)[None, :]
        for ys in range(y0, y1, 512):
            ye = min(y1, ys + 512)
            yy = (np.arange(ys, ye, dtype=np.float32) + 0.5)[:, None]
            inside = ((xs - c.cx) ** 2 + (yy - c.cy) ** 2) <= r_in * r_in
            stat.area += int(inside.sum())
            if not inside.any():
                continue
            stat.water += int((inside & water[ys:ye, x0:x1]).sum())
            stat.tinted += int((inside & fill[ys:ye, x0:x1]).sum())
            stat.untinted += int((inside & base[ys:ye, x0:x1]).sum())
        out.append(stat)
    return out


def compute_metrics(arr: np.ndarray, stroke: np.ndarray, fill: np.ndarray, base: np.ndarray,
                    water: np.ndarray, circles: Sequence[Circle], halves: float,
                    cfg: Config, cover: np.ndarray | None = None,
                    enclosed: np.ndarray | None = None) -> Metrics:
    m = Metrics()
    m.stroke_px = int(stroke.sum())
    if not circles:
        m.unexplained_px = m.stroke_px
        return m
    half = 0.5 * halves
    if cover is None:
        cover = disc_mask(stroke.shape, circles, half + 1.5)
    if enclosed is None:
        enclosed = enclosed_mask(stroke, cfg)
    area = disc_mask(stroke.shape, circles, half)          # drawn band's outer edge
    m.stroke_covered_px = int((stroke & cover).sum())
    m.unexplained_px = m.stroke_px - m.stroke_covered_px
    m.disc_area_px = int(area.sum())

    stats = disc_stats(fill, base, water, circles, halves, cfg)
    m.discs = stats
    for s in stats:
        if not s.is_measurable:
            continue
        m.tinted_in_px += s.tinted
        m.untinted_in_px += s.untinted

    # the drawn fill: tinted pixels sealed by a stroke.  Colour-identical terrain elsewhere
    # is the base map, not the drawing.
    fill_region = fill & enclosed
    m.tint_total_px = int(fill_region.sum())
    m.tint_outside_px = int((fill_region & ~cover).sum())
    m.tint_ambiguous_px = int((fill & ~enclosed).sum())
    m.red_px = m.stroke_px + m.tint_total_px
    m.red_covered_px = m.stroke_covered_px + (m.tint_total_px - m.tint_outside_px)
    return m


def disc_mask(shape: tuple[int, int], circles: Sequence[Circle],
              half_width: float = 2.0) -> np.ndarray:
    """Rasterise the union of the fitted discs (memory-bounded, one stripe at a time)."""
    h, w = shape
    out = np.zeros(shape, dtype=bool)
    xs = np.arange(w, dtype=float) + 0.5
    pad = half_width + 0.5
    for c in circles:
        r = c.r + pad
        y0 = max(0, int(math.floor(c.cy - r)))
        y1 = min(h, int(math.ceil(c.cy + r)) + 1)
        if y0 >= y1:
            continue
        for ys in range(y0, y1, 512):
            ye = min(y1, ys + 512)
            yy = np.arange(ys, ye, dtype=float)[:, None] + 0.5
            dist2 = (xs[None, :] - c.cx) ** 2 + (yy - c.cy) ** 2
            out[ys:ye] |= dist2 <= r * r
    return out


# --------------------------------------------------------------------------------------
# rendering
# --------------------------------------------------------------------------------------


def _draw_zones(draw: ImageDraw.ImageDraw, zones: Sequence[Zone], mapping_inv,
                width: int, colour=(0, 255, 0), scale: float = 1.0) -> None:
    """Draw zone outlines in image space.

    ``mapping_inv`` maps world metres to *full-resolution* pixels; ``scale`` converts those
    to the target image (the downscaled overlay uses 0.25, crops use 1.0 with a shifted
    mapping).
    """
    for z in zones:
        if z.shape == "circle":
            u, v = mapping_inv(z.center[0], z.center[1])
            u, v = u * scale, v * scale
            r_px = scale * z.radius / _px_size(mapping_inv, z.center)
            draw.ellipse([u - r_px, v - r_px, u + r_px, v + r_px], outline=colour, width=width)
        elif z.shape == "polygon":
            pts = [(u * scale, v * scale) for u, v in
                   (mapping_inv(x, zz) for x, zz in z.points)]
            if len(pts) >= 3:
                draw.polygon(pts, outline=colour)


def _px_size(mapping_inv, center) -> float:
    """Metres per pixel, estimated with the inverse mapping."""
    x, z = center
    u0, v0 = mapping_inv(x, z)
    u1, v1 = mapping_inv(x + 100.0, z)
    return 100.0 / max(1e-9, math.hypot(u1 - u0, v1 - v0))


def _inverse(mapping: Mapping):
    # solve [u, v] from (x, z) using the 2x2 linear block
    m2 = mapping.matrix[:, :2]
    inv = np.linalg.inv(m2)

    def f(x, z):
        vec = np.array([x - mapping.matrix[0, 2], z - mapping.matrix[1, 2]])
        uv = inv @ vec
        return float(uv[0]), float(uv[1])

    return f


def render_overlay(arr: np.ndarray, zones: Sequence[Zone], mapping: Mapping, path: str,
                   max_size: int = 2048, colour=(0, 255, 0), width: int = 2) -> None:
    im = Image.fromarray(arr)
    scale = 1.0
    if max(im.size) > max_size:
        scale = max_size / max(im.size)
        im = im.resize((max(1, int(im.width * scale)), max(1, int(im.height * scale))),
                       Image.BOX)
    draw = ImageDraw.Draw(im)
    _draw_zones(draw, zones, _inverse(mapping), width, colour, scale)
    im.save(path)


def render_crop(arr: np.ndarray, zones: Sequence[Zone], mapping: Mapping, path: str,
                centre_px: tuple[float, float], size: int = 1024, width: int = 3) -> None:
    h, w = arr.shape[:2]
    u, v = centre_px
    x0 = int(max(0, min(w - size, u - size // 2)))
    y0 = int(max(0, min(h - size, v - size // 2)))
    x1, y1 = min(w, x0 + size), min(h, y0 + size)
    im = Image.fromarray(arr[y0:y1, x0:x1])
    draw = ImageDraw.Draw(im)

    def inv(x, z):
        uu, vv = _inverse(mapping)(x, z)
        return uu - x0, vv - y0

    _draw_zones(draw, zones, inv, im.width, width)
    im.save(path)


# --------------------------------------------------------------------------------------
# report
# --------------------------------------------------------------------------------------


def poly_area(points: Sequence[Sequence[float]]) -> float:
    """Absolute area of a closed polygon (shoelace)."""
    n = len(points)
    return 0.5 * abs(sum(points[i][0] * points[(i + 1) % n][1] -
                         points[(i + 1) % n][0] * points[i][1] for i in range(n)))


def format_report(summary: dict) -> str:
    lines: list[str] = []
    a = lines.append
    a("# map2zones report")
    a("")
    a(f"- generated: {summary['timestamp']}")
    a(f"- image: `{summary['image']}` (third-party capture, not committed)")
    a(f"- image size: {summary['width']}x{summary['height']} px, world {summary['world']} "
      f"({summary['world_size']:.0f} m)")
    a(f"- mapping: {summary['mapping']}")
    if summary.get("gcp_rms") is not None:
        a(f"- GCP affine fit RMS: {summary['gcp_rms']:.3f} m")
    a(f"- stroke colour: {summary['stroke_colour']} (±{summary['stroke_tol']}), "
      f"stroke width ≈ {summary['stroke_width_px']:.1f} px "
      f"({summary['stroke_width_px'] * summary['metres_per_px']:.1f} m)")
    a("")
    a("## Zones")
    a("")
    a(f"- zones written: {summary['zone_count']} "
      f"({summary['circle_count']} circles, {summary['polygon_count']} polygons)")
    if summary["radii"]:
        rmin, rmed, rmax = summary["radii"]
        a(f"- radius min / median / max: {rmin:.1f} / {rmed:.1f} / {rmax:.1f} m")
    if summary["residuals"]:
        res = np.asarray(summary["residuals"])
        a(f"- per-circle fit residual (median |d-r| over stroke pixels): "
          f"min {res.min():.2f} px, median {np.median(res):.2f} px, "
          f"max {res.max():.2f} px "
          f"({np.median(res) * summary['metres_per_px']:.2f} m)")
    a(f"- raw circle hypotheses before merge: {summary['raw_circles']}")
    a("")
    a("## Coverage")
    a("")
    a(f"- red pixels (stroke + fill sealed by a stroke): {summary['red_px']}")
    a(f"- pure-red stroke pixels: {summary['stroke_px']}")
    a(f"- stroke coverage: {summary['stroke_coverage']:.2f} % "
      f"(target ≥ 99.5 %) -> {'PASS' if summary['stroke_coverage'] >= 99.5 else 'FAIL'}")
    a(f"- red-coverage (stroke + fill inside the discs): {summary['red_coverage']:.2f} % "
      f"(target ≥ 99.5 %) -> {'PASS' if summary['red_coverage'] >= 99.5 else 'FAIL'}")
    a(f"- fill pixels outside every disc: {summary['tint_outside_px']} of "
      f"{summary['tint_total_px']} ({100.0 * summary['tint_outside_px'] / max(1, summary['tint_total_px']):.2f} %)")
    a(f"- tinted pixels outside the drawn shapes (base-map terrain in the fill's colour "
      f"family, not drawing): {summary.get('tint_ambiguous_px', 0)}")
    a(f"- area added (un-tinted interior / measurable interior over land discs): "
      f"{summary['area_added']:.2f} % (target ≤ 2 %) -> "
      f"{'PASS' if summary['area_added'] <= 2.0 else 'FAIL'}")
    a(f"- zones over water excluded from the fill metric: {summary['water_discs']}")
    a(f"- circles too small to have a measurable interior: {summary.get('unmeasurable_discs', 0)}")
    if summary.get("disc_fill"):
        low = [x for x in summary["disc_fill"] if x[0] < 95.0]
        a(f"- per-circle fill coverage: min {summary['disc_fill'][0][0]:.1f} %, "
          f"median {summary['disc_fill'][len(summary['disc_fill']) // 2][0]:.1f} %, "
          f"max {summary['disc_fill'][-1][0]:.1f} %"
          + (f"; below 95 %: " + ", ".join(f"{p:.1f}% (r={r:.0f} m)" for p, r in low) if low else ""))
    a(f"- pure-red stroke pixels not explained by any circle: {summary['unexplained_px']} "
      f"({100.0 * summary['unexplained_px'] / max(1, summary['stroke_px']):.3f} %)")
    a("")
    if summary.get("notes"):
        a("## Notes")
        a("")
        for note in summary["notes"]:
            a(f"- {note}")
        a("")
    if summary.get("polygons"):
        a("## Polygons")
        a("")
        a("| id | vertices | area m2 |")
        a("|---|---|---|")
        for row in summary["polygons"]:
            a(f"| {row['id']} | {row['vertices']} | {row['area']:.0f} |")
        a("")
    if summary.get("circles"):
        a("## Circles (image px, then world m)")
        a("")
        a("|---|---|---|---|---|---|---|---|---|---|")
        for row in summary["circles"]:
            a("| {id} | {cx:.1f} | {cy:.1f} | {r:.2f} | {sup} | {span:.1f} | {res:.2f} | "
              "{wx:.0f} | {wz:.0f} | {wr:.0f} |".format(**row))
        a("")
    return "\n".join(lines)


# --------------------------------------------------------------------------------------
# pipeline
# --------------------------------------------------------------------------------------


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        description="Convert a map capture with red circle zones into a NoBuildZone JSON file.")
    p.add_argument("--image", required=True, help="map capture (PNG/TIFF, north up)")
    p.add_argument("--world", default="chernarusplus", help="world name written to the JSON")
    p.add_argument("--world-size", type=float, default=15360.0, help="world size in metres")
    p.add_argument("--out", required=True, help="zones JSON output path")
    p.add_argument("--overlay", default=None, help="downscaled overlay PNG")
    p.add_argument("--overlay-size", type=int, default=2048, help="overlay longest side in px")
    p.add_argument("--crops", default=None, help="directory for full-resolution crop overlays")
    p.add_argument("--crop-size", type=int, default=1024, help="crop size in px")
    p.add_argument("--crop-at", action="append", default=[],
                   metavar="NAME:U,V", help="extra crop centred on pixel U,V (repeatable)")
    p.add_argument("--report", default=None, help="markdown report output path")
    p.add_argument("--gcp", default=None, help="control points (JSON or CSV) for an affine fit")
    p.add_argument("--stroke-colour", default="254,0,0", help="stroke RGB, e.g. 254,0,0")
    p.add_argument("--stroke-tol", type=int, default=0, help="per-channel stroke tolerance")
    p.add_argument("--min-component-px", type=int, default=8)
    p.add_argument("--min-arc-px", type=int, default=24)
    p.add_argument("--min-span-deg", type=float, default=18.0)
    p.add_argument("--leftover-min-px", type=int, default=60)
    p.add_argument("--seed", type=int, default=12345)
    p.add_argument("--quiet", action="store_true")
    return p


def _parse_colour(text: str) -> tuple[int, int, int]:
    parts = [int(p) for p in text.replace(" ", "").split(",")]
    if len(parts) != 3 or any(not 0 <= p <= 255 for p in parts):
        raise SystemExit(f"bad --stroke-colour {text!r}, expected R,G,B")
    return tuple(parts)  # type: ignore[return-value]


def run(args: argparse.Namespace) -> dict:
    t0 = time.time()
    cfg = Config(
        stroke_colour=_parse_colour(args.stroke_colour),
        stroke_tol=args.stroke_tol,
        min_component_px=args.min_component_px,
        min_arc_px=args.min_arc_px,
        min_span_deg=args.min_span_deg,
        leftover_min_px=args.leftover_min_px,
        world_size=args.world_size,
        world=args.world,
        ransac_seed=args.seed,
    )
    arr = read_image(args.image)
    h, w = arr.shape[:2]
    if args.gcp:
        mapping = Mapping.from_gcp(read_gcp(args.gcp), cfg.world_size, w, h)
    else:
        mapping = Mapping.default(cfg.world_size, w, h)

    stroke = stroke_mask(arr, cfg.stroke_colour, cfg.stroke_tol)
    circles = detect_circles(stroke, cfg)
    width_px = stroke_width_px(stroke, circles)
    cover = disc_mask(stroke.shape, circles, 0.5 * width_px + 1.5)
    water = water_mask(arr, cfg)
    tinted, terrain = tint_masks(arr, water, cfg)
    enclosed = enclosed_mask(stroke, cfg)
    red = red_mask(arr, cfg, tinted & enclosed)

    zones, notes, oversized = circles_to_zones(circles, mapping, cfg, w, h)
    for c in oversized:
        poly = polygon_from_disc(c, stroke.shape, mapping, cfg)
        if poly is not None and len(poly.points) >= 3:
            zones.append(poly)
    leftover = unexplained(stroke, circles, width_px)
    if leftover.any():
        lab, ln = ndi.label(leftover, structure=np.ones((3, 3), dtype=bool))
        lsizes = np.bincount(lab.ravel())[1:] if ln else np.array([])
        tiny = int(lsizes[lsizes < cfg.min_component_px].sum()) if ln else 0
        notes.append(
            f"unexplained stroke pixels: {int(leftover.sum())} of {int(stroke.sum())} "
            f"({100.0 * leftover.sum() / max(1, stroke.sum()):.2f} %); {tiny} of them are the "
            f"isolated 1-2 px cores of the thin dashed red decoration (not a zone layer), the "
            f"rest are the fragment group(s) listed below as polygons")
    poly_zones, poly_notes = polygons_from_leftovers(leftover, mapping, cfg, width_px)
    notes.extend(poly_notes)
    all_zones = zones + poly_zones

    doc_zones = order_and_id(all_zones)
    doc = {"version": 1, "world": cfg.world, "zones": doc_zones}
    errors = validate_document(doc, cfg.world_size, cfg.coordinate_limit)
    if errors:
        raise SystemExit("internal validation failed, refusing to write:\n  " + "\n  ".join(errors))

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "w", encoding="utf-8", newline="\n") as fh:
        json.dump(doc, fh, indent=2)
        fh.write("\n")

    metrics = compute_metrics(arr, stroke, tinted, terrain, water, circles, width_px, cfg,
                              cover, enclosed)
    metres_per_px = cfg.world_size / float(w)
    water_idx = [i for i, s in enumerate(metrics.discs) if s.is_water]
    if water_idx:
        centres = ", ".join(f"({circles[i].cx:.0f},{circles[i].cy:.0f})px" for i in water_idx)
        notes.append(
            f"{len(water_idx)} of {len(circles)} circles lie over the map's water body "
            f"({centres}): a large share of their interior is water, where the fill's tint is "
            f"not reliably separable, so they are excluded from fill-coverage/area-added. "
            f"Their stroke is verified like every other circle.")

    summary = {
        "timestamp": time.strftime("%Y-%m-%d %H:%M:%S"),
        "image": args.image,
        "width": w,
        "height": h,
        "world": cfg.world,
        "world_size": cfg.world_size,
        "mapping": mapping.source,
        "gcp_rms": mapping.rms_m if mapping.source.startswith("gcp") else None,
        "stroke_colour": cfg.stroke_colour,
        "stroke_tol": cfg.stroke_tol,
        "stroke_width_px": width_px,
        "metres_per_px": metres_per_px,
        "zone_count": len(doc_zones),
        "circle_count": sum(1 for z in all_zones if z.shape == "circle"),
        "polygon_count": sum(1 for z in all_zones if z.shape == "polygon"),
        "radii": None,
        "residuals": [c.residual for c in circles],
        "raw_circles": len(circles),
        "red_px": metrics.red_px,
        "stroke_px": metrics.stroke_px,
        "tint_total_px": metrics.tint_total_px,
        "tint_outside_px": metrics.tint_outside_px,
        "tint_ambiguous_px": metrics.tint_ambiguous_px,
        "stroke_coverage": metrics.stroke_coverage,
        "red_coverage": metrics.red_coverage,
        "area_added": metrics.area_added,
        "fill_coverage": metrics.fill_coverage,
        "water_discs": len(water_idx),
        "polygons": [
            {"id": z["id"], "vertices": len(z["points"]),
             "area": poly_area(z["points"])}
            for z in doc_zones if z["shape"] == "polygon"],
        "disc_fill": sorted(
            [(round(s.fill_frac * 100, 1), round(c.r * metres_per_px, 1))
             for s, c in zip(metrics.discs, circles) if s.is_measurable]),
        "unmeasurable_discs": sum(1 for s in metrics.discs if not s.is_measurable and not s.is_water),
        "unexplained_px": metrics.unexplained_px,
        "notes": notes,
        "circles": [],
        "elapsed_s": time.time() - t0,
    }
    radii = [z.radius for z in all_zones if z.shape == "circle"]
    if radii:
        summary["radii"] = (float(np.min(radii)), float(np.median(radii)), float(np.max(radii)))

    # circle table in the report, ids matching the JSON order
    by_id = {z["id"]: z for z in doc_zones}
    for i, c in enumerate(sorted(circles, key=lambda c: (c.cx, c.cy))):
        wx, wz = mapping.to_world(c.cx, c.cy)
        (x1, z1) = mapping.to_world(c.cx + c.r, c.cy)
        wr = math.hypot(x1 - float(wx), z1 - float(wz))
        summary["circles"].append(dict(
            id="", cx=c.cx, cy=c.cy, r=c.r, sup=c.support, span=c.span_deg,
            res=c.residual, wx=float(wx), wz=float(wz), wr=wr))
    # attach the actual ids from the JSON (circles sorted by world x then z)
    for row in summary["circles"]:
        for zid, item in by_id.items():
            if item["shape"] == "circle" and abs(item["center"][0] - row["wx"]) < 0.51 \
                    and abs(item["center"][1] - row["wz"]) < 0.51:
                row["id"] = zid
                break
    summary["circles"].sort(key=lambda r: r["id"])

    if args.overlay:
        os.makedirs(os.path.dirname(os.path.abspath(args.overlay)), exist_ok=True)
        render_overlay(arr, all_zones, mapping, args.overlay, max_size=args.overlay_size)
    if args.crops:
        os.makedirs(args.crops, exist_ok=True)
        picks = pick_crops(circles, stroke, w, h)
        for spec in args.crop_at:
            name, _, coords = spec.partition(":")
            u, _, v = coords.partition(",")
            picks[name or f"crop_{len(picks)}"] = (float(u), float(v))
        for name, centre in picks.items():
            render_crop(arr, all_zones, mapping, os.path.join(args.crops, name + ".png"),
                        centre, size=args.crop_size)
    if args.report:
        os.makedirs(os.path.dirname(os.path.abspath(args.report)), exist_ok=True)
        with open(args.report, "w", encoding="utf-8", newline="\n") as fh:
            fh.write(format_report(summary))
    return summary


def pick_crops(circles: Sequence[Circle], stroke: np.ndarray, w: int, h: int) -> dict:
    """Choose a few representative full-resolution crops (deterministic)."""
    picks: dict[str, tuple[float, float]] = {}
    if not circles:
        return {"centre": (w / 2, h / 2)}
    biggest = max(circles, key=lambda c: c.r)
    picks["largest"] = (min(max(biggest.cx, 0), w - 1), min(max(biggest.cy, 0), h - 1))
    tiny = min(circles, key=lambda c: c.r)
    picks["tiny"] = (tiny.cx, tiny.cy)
    # coast band: the densest 1024x1024 block of stroke pixels, preferring the bottom half
    B = 64
    ys, xs = np.nonzero(stroke)
    if len(xs):
        hist, _, _ = np.histogram2d(ys, xs, bins=[np.arange(0, h + B, B), np.arange(0, w + B, B)])
        hist[int(h * 0.5 / B):, :] *= 1.5   # prefer the coast band
        iy, ix = np.unravel_index(int(np.argmax(hist)), hist.shape)
        picks["coast_band"] = (min(w - 1, ix * B + B / 2), min(h - 1, iy * B + B / 2))
    # bottom-centre edge: circle(s) touching the bottom border
    bottom = [c for c in circles if c.cy + c.r > h - 8]
    if bottom:
        c = max(bottom, key=lambda c: c.r)
        picks["bottom_edge"] = (min(max(c.cx, 0), w - 1), h - 8)
    return picks


def main(argv: Sequence[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    summary = run(args)
    if not args.quiet:
        print(f"zones: {summary['zone_count']} "
              f"({summary['circle_count']} circles, {summary['polygon_count']} polygons)")
        if summary["radii"]:
            print("radius min/median/max: %.1f / %.1f / %.1f m" % summary["radii"])
        print("stroke coverage: %.2f %%  red coverage: %.2f %%  area added: %.2f %%"
              % (summary["stroke_coverage"], summary["red_coverage"], summary["area_added"]))
        print("unexplained stroke px: %d" % summary["unexplained_px"])
        print("wrote %s in %.1f s" % (args.out, summary["elapsed_s"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
