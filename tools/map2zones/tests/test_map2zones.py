"""Tests for tools/map2zones.  Every image here is synthetic; NoBuild.png is never read."""

from __future__ import annotations

import json
import math
import pathlib
import sys

import numpy as np
import pytest
from PIL import Image, ImageDraw

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

import map2zones as mz  # noqa: E402

RED = (254, 0, 0)
BG = (58, 88, 44)          # green-ish "terrain", dominance 0
FILL = (101, 63, 33)       # dark red tint over terrain, dominance ~38


# --------------------------------------------------------------------------------------
# helpers
# --------------------------------------------------------------------------------------


def canvas(w: int = 512, h: int = 512, bg=BG) -> np.ndarray:
    arr = np.zeros((h, w, 3), dtype=np.uint8)
    arr[:, :] = bg
    return arr


def draw_ring(arr: np.ndarray, cx: float, cy: float, r: float, width: int = 4,
              fill=None, colour=RED) -> np.ndarray:
    """Ring whose *centreline* radius is r (PIL draws the outline inwards)."""
    im = Image.fromarray(arr.copy())
    d = ImageDraw.Draw(im)
    if fill is not None:
        d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=fill)
    outer = r + width / 2.0
    d.ellipse([cx - outer, cy - outer, cx + outer, cy + outer], outline=colour, width=width)
    return np.array(im)


def draw_bar(arr: np.ndarray, x0, y0, x1, y1, width: int = 6) -> np.ndarray:
    im = Image.fromarray(arr.copy())
    d = ImageDraw.Draw(im)
    d.line([x0, y0, x1, y1], fill=RED, width=width)
    return np.array(im)


def detect(arr: np.ndarray, **kw) -> list:
    cfg = mz.Config(**{"min_span_deg": 10.0, **kw})
    return mz.detect_circles(mz.stroke_mask(arr), cfg)


def one_circle(circles):
    assert len(circles) == 1, f"expected exactly one circle, got {[(c.cx, c.cy, c.r) for c in circles]}"
    return circles[0]


def write_image(tmp_path, arr) -> str:
    p = tmp_path / "capture.png"
    Image.fromarray(arr).save(p)
    return str(p)


# --------------------------------------------------------------------------------------
# detection
# --------------------------------------------------------------------------------------


def test_single_circle_center_and_radius():
    arr = draw_ring(canvas(), 180.0, 210.0, 40.0, width=4)
    c = one_circle(detect(arr))
    assert abs(c.cx - 180.0) <= 1.0
    assert abs(c.cy - 210.0) <= 1.0
    assert abs(c.r - 40.0) <= 1.0


def test_circle_with_fill_is_still_fitted():
    arr = draw_ring(canvas(), 260.0, 250.0, 60.0, width=5, fill=FILL)
    c = one_circle(detect(arr))
    assert abs(c.cx - 260.0) <= 1.0 and abs(c.r - 60.0) <= 1.0


def test_two_disjoint_circles():
    arr = draw_ring(canvas(), 120.0, 140.0, 30.0)
    arr = draw_ring(arr, 380.0, 350.0, 55.0)
    circles = sorted(detect(arr), key=lambda c: c.cx)
    assert len(circles) == 2
    assert abs(circles[0].cx - 120.0) <= 1.0 and abs(circles[0].r - 30.0) <= 1.0
    assert abs(circles[1].cy - 350.0) <= 1.0 and abs(circles[1].r - 55.0) <= 1.0


def test_overlapping_circles_are_split():
    arr = draw_ring(canvas(), 200.0, 250.0, 70.0, width=4)
    arr = draw_ring(arr, 300.0, 250.0, 70.0, width=4)
    circles = sorted(detect(arr), key=lambda c: c.cx)
    assert len(circles) == 2, [(c.cx, c.cy, c.r) for c in circles]
    assert abs(circles[0].cx - 200.0) <= 1.5 and abs(circles[0].r - 70.0) <= 1.5
    assert abs(circles[1].cx - 300.0) <= 1.5 and abs(circles[1].r - 70.0) <= 1.5


def test_circle_cut_by_image_edge():
    arr = draw_ring(canvas(), 6.0, 200.0, 60.0, width=4)   # centre just inside, most of the disc off-image
    c = one_circle(detect(arr))
    assert abs(c.cx - 6.0) <= 2.0 and abs(c.r - 60.0) <= 2.0


def test_fragmented_arcs_of_one_circle_merge():
    arr = canvas()
    arr = draw_ring(arr, 256.0, 256.0, 90.0, width=4)
    arr[250:262, :] = BG                      # wipe a horizontal band -> two arcs
    circles = detect(arr)
    c = one_circle(circles)                   # must merge into one zone, not two
    assert abs(c.cx - 256.0) <= 2.0 and abs(c.r - 90.0) <= 2.0


def test_tiny_circle():
    arr = draw_ring(canvas(), 100.0, 100.0, 3.0, width=2)
    c = one_circle(detect(arr))
    assert abs(c.cx - 100.0) <= 1.5 and abs(c.r - 3.0) <= 1.5


def test_no_red_means_no_zones():
    arr = canvas()
    arr[10:60, 10:60] = (200, 120, 60)        # red-ish terrain, wrong colour
    assert detect(arr) == []


def test_dashed_thin_red_marks_are_not_zones():
    """The capture carries a separate thin dashed red layer: isolated 1-2 px dots."""
    arr = canvas()
    for i in range(40):
        x = 60 + i * 8
        y = 100 + int(20 * math.sin(i / 6.0))
        arr[y, x] = RED
        arr[y + 1, x] = RED
    circles = detect(arr)
    assert circles == []


def test_straight_bar_is_not_a_circle():
    arr = draw_bar(canvas(), 100, 300, 400, 320, width=6)
    assert detect(arr) == []


# --------------------------------------------------------------------------------------
# polygon fallback + metrics
# --------------------------------------------------------------------------------------


def test_polygon_fallback_for_uncircleable_region():
    arr = draw_bar(canvas(), 120, 200, 380, 260, width=8)
    cfg = mz.Config(min_span_deg=18.0, leftover_min_px=60)
    stroke = mz.stroke_mask(arr)
    circles = mz.detect_circles(stroke, cfg)
    assert circles == []
    leftover = mz.unexplained(stroke, circles, 4.0)
    assert leftover.sum() > 60
    mapping = mz.Mapping.default(1536.0, arr.shape[1], arr.shape[0])
    zones, notes = mz.polygons_from_leftovers(leftover, mapping, cfg, 4.0)
    assert len(zones) == 1 and zones[0].shape == "polygon"
    assert 3 <= len(zones[0].points) <= 512
    assert notes and "polygon fallback" in notes[0]


def test_coverage_metrics_high_for_clean_circle():
    arr = draw_ring(canvas(), 256.0, 256.0, 100.0, width=6, fill=FILL)
    cfg = mz.Config()
    stroke = mz.stroke_mask(arr)
    circles = mz.detect_circles(stroke, cfg)
    hw = mz.stroke_width_px(stroke, circles)
    cover = mz.disc_mask(stroke.shape, circles, hw / 2 + 1.5)
    water = mz.water_mask(arr, cfg)
    tinted, terrain = mz.tint_masks(arr, water, cfg)
    m = mz.compute_metrics(arr, stroke, tinted, terrain, water, circles, hw, cfg, cover)
    assert m.stroke_coverage >= 99.5
    assert m.red_coverage >= 99.0
    assert m.area_added <= 2.0
    assert m.discs[0].fill_frac > 0.95


def test_missed_circle_lowers_coverage():
    """Metric must be able to fail: remove one of two circles from the fit set."""
    arr = draw_ring(canvas(), 150.0, 150.0, 40.0, width=4, fill=FILL)
    arr = draw_ring(arr, 380.0, 380.0, 40.0, width=4, fill=FILL)
    cfg = mz.Config()
    stroke = mz.stroke_mask(arr)
    circles = mz.detect_circles(stroke, cfg)
    assert len(circles) == 2
    keep = [c for c in circles if c.cx < 300]
    hw = mz.stroke_width_px(stroke, keep)
    cover = mz.disc_mask(stroke.shape, keep, hw / 2 + 1.5)
    water = mz.water_mask(arr, cfg)
    tinted, terrain = mz.tint_masks(arr, water, cfg)
    m = mz.compute_metrics(arr, stroke, tinted, terrain, water, keep, hw, cfg, cover)
    assert m.stroke_coverage < 80.0
    assert m.red_coverage < 80.0


# --------------------------------------------------------------------------------------
# mapping and JSON
# --------------------------------------------------------------------------------------


def test_world_mapping_flips_z_axis():
    arr = draw_ring(canvas(512, 512), 256.0, 40.0, 20.0)
    mapping = mz.Mapping.default(15360.0, 512, 512)
    x, z = mapping.to_world(256.0, 40.0)
    assert abs(x - 7680.0) <= 30.0
    assert z > 14000.0, "top of the image must map to the north edge (large z)"
    x2, z2 = mapping.to_world(256.0, 472.0)
    assert z2 < 2000.0


def test_default_mapping_uses_pixel_centres():
    mapping = mz.Mapping.default(15360.0, 8192, 8192)
    x, z = mapping.to_world(0.0, 0.0)
    assert x == pytest.approx(0.9375)
    assert z == pytest.approx(15360.0 - 0.9375)
    x, z = mapping.to_world(8191.0, 8191.0)
    assert x == pytest.approx(15360.0 - 0.9375)
    assert z == pytest.approx(0.9375)


def test_gcp_affine_mapping(tmp_path):
    # three points, world = pixel * 3 (m), z flipped
    pts = [{"px": [0, 0], "world": [0, 1536]},
           {"px": [512, 0], "world": [1536, 1536]},
           {"px": [0, 512], "world": [0, 0]}]
    path = tmp_path / "gcp.json"
    path.write_text(json.dumps(pts), encoding="utf-8")
    mapping = mz.Mapping.from_gcp(mz.read_gcp(str(path)), 1536.0, 512, 512)
    assert mapping.rms_m is not None and mapping.rms_m < 1e-6
    x, z = mapping.to_world(100.0, 50.0)
    assert x == pytest.approx(300.0) and z == pytest.approx(1386.0)


def test_zone_ids_sorted_by_x_then_z():
    zones = [
        mz.Zone("circle", (900.0, 500.0), 40.0),
        mz.Zone("circle", (100.0, 800.0), 40.0),
        mz.Zone("circle", (100.0, 200.0), 40.0),
    ]
    doc = mz.order_and_id(zones)
    assert [z["id"] for z in doc] == ["z001", "z002", "z003"]
    assert [z["center"] for z in doc] == [[100.0, 200.0], [100.0, 800.0], [900.0, 500.0]]
    assert all(z["enabled"] is True for z in doc)
    assert all(z["name"].startswith("Circle ") for z in doc)


def test_validation_rejects_bad_documents():
    good = {"version": 1, "world": "chernarusplus",
            "zones": [{"id": "z001", "name": "a", "enabled": True, "shape": "circle",
                       "center": [100.0, 200.0], "radius": 10.0}]}
    assert mz.validate_document(good, 15360.0) == []
    bad_version = json.loads(json.dumps(good))
    bad_version["version"] = 2
    assert mz.validate_document(bad_version, 15360.0)
    bad_radius = json.loads(json.dumps(good))
    bad_radius["zones"][0]["radius"] = 0.0
    assert mz.validate_document(bad_radius, 15360.0)
    bad_centre = json.loads(json.dumps(good))
    bad_centre["zones"][0]["center"] = [-2000.0, 200.0]
    assert mz.validate_document(bad_centre, 15360.0)
    dup = json.loads(json.dumps(good))
    dup["zones"].append(dict(dup["zones"][0]))
    assert mz.validate_document(dup, 15360.0)


# --------------------------------------------------------------------------------------
# end to end
# --------------------------------------------------------------------------------------


def test_overlay_draws_circles_at_the_right_place(tmp_path):
    """The downscaled overlay must scale the radius, not only the centre."""
    arr = canvas(600, 600)
    zone = mz.Zone(shape="circle", center=(600.0, 1200.0), radius=90.0)  # px (200,200) r 30
    path = tmp_path / "overlay.png"
    mapping = mz.Mapping.default(1800.0, 600, 600)
    mz.render_overlay(arr, [zone], mapping, str(path), max_size=300)
    im = np.asarray(Image.open(path).convert("RGB")).astype(int)
    green = (im[:, :, 1] > 200) & (im[:, :, 0] < 80) & (im[:, :, 2] < 80)
    ys, xs = np.nonzero(green)
    assert green.sum() > 10, "no outline drawn"
    d = np.hypot(xs - 100.0, ys - 100.0)   # overlay is 300x300: centre /2, radius 15
    assert abs(float(d.mean()) - 15.0) < 2.0, f"outline radius {d.mean():.1f} px, expected 15"


def test_cli_end_to_end(tmp_path):
    arr = canvas(600, 600)
    arr = draw_ring(arr, 200.0, 200.0, 50.0, width=4, fill=FILL)
    arr = draw_ring(arr, 400.0, 420.0, 30.0, width=4, fill=FILL)
    image = write_image(tmp_path, arr)
    out = tmp_path / "out" / "zones.json"
    overlay = tmp_path / "out" / "overlay.png"
    report = tmp_path / "out" / "report.md"
    crops = tmp_path / "out" / "crops"
    rc = mz.main([
        "--image", image, "--world-size", "1800", "--world", "chernarusplus",
        "--out", str(out), "--overlay", str(overlay), "--report", str(report),
        "--crops", str(crops), "--quiet",
    ])
    assert rc == 0
    doc = json.loads(out.read_text(encoding="utf-8"))
    assert doc["version"] == 1 and doc["world"] == "chernarusplus"
    assert len(doc["zones"]) == 2
    assert mz.validate_document(doc, 1800.0) == []
    assert overlay.exists() and overlay.stat().st_size > 0
    text = report.read_text(encoding="utf-8")
    for needle in ("stroke coverage", "red-coverage", "area added", "radius min / median / max"):
        assert needle in text
    assert "PASS" in text
    assert any(crops.glob("*.png"))


def test_cli_no_red_writes_empty_valid_file(tmp_path):
    image = write_image(tmp_path, canvas())
    out = tmp_path / "zones.json"
    mz.main(["--image", image, "--out", str(out), "--quiet"])
    doc = json.loads(out.read_text(encoding="utf-8"))
    assert doc == {"version": 1, "world": "chernarusplus", "zones": []}
    assert mz.validate_document(doc, 15360.0) == []


def test_offmap_centre_becomes_polygon(tmp_path):
    """A real circle whose centre is >1000 m off-map must not be dropped nor break the schema."""
    arr = canvas(512, 512)
    arr = draw_ring(arr, -400.0, 256.0, 500.0, width=5)   # only the right rim is on the map
    image = write_image(tmp_path, arr)
    out = tmp_path / "zones.json"
    mz.main(["--image", image, "--world-size", "1536", "--out", str(out), "--quiet"])
    doc = json.loads(out.read_text(encoding="utf-8"))
    assert len(doc["zones"]) == 1
    zone = doc["zones"][0]
    assert zone["shape"] == "polygon", "centre at x=-1200 m cannot be a circle in the schema"
    assert len(zone["points"]) >= 3
    assert mz.validate_document(doc, 1536.0) == []


def test_cli_polygon_zone_written(tmp_path):
    arr = draw_bar(canvas(600, 600), 100, 200, 500, 260, width=8)
    image = write_image(tmp_path, arr)
    out = tmp_path / "zones.json"
    report = tmp_path / "report.md"
    mz.main(["--image", image, "--out", str(out), "--report", str(report), "--quiet"])
    doc = json.loads(out.read_text(encoding="utf-8"))
    assert len(doc["zones"]) == 1
    assert doc["zones"][0]["shape"] == "polygon"
    assert len(doc["zones"][0]["points"]) >= 3
    assert mz.validate_document(doc, 15360.0) == []
    assert "polygon fallback" in report.read_text(encoding="utf-8")
