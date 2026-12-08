# map2zones

Offline converter: a map capture with hand-drawn **red circles** in, a NoBuildZone
`zones_<world>.json` out (schema: `docs/PLAN.md` §4).

The capture is third-party artwork (an iZurvive export in our case) and is **never committed**;
the tool only takes its path. Nothing here talks to the game: it is a plain Python script.

```
python tools/map2zones/map2zones.py \
    --image /path/to/capture.png \
    --world-size 15360 --world chernarusplus \
    --out defaults/zones_chernarusplus.json \
    --overlay _out/overlay_full.png --crops _out/overlay_crops --report _out/report.md
```

Requirements: Python 3.10+, `numpy`, `scipy`, `pillow` (tests also need `pytest`). No OpenCV,
no scikit-image, no network, no writes outside the paths you pass.

## How it works

1. **Stroke mask.** Pixels equal to the stroke colour (default exactly `(254, 0, 0)`) are the
   zone outlines. The exact colour is the discriminator: the base map also contains red-ish
   terrain, text and icons, but at other values. `--stroke-tol` widens the match if a capture
   is JPEG-ish.
2. **Connected arcs.** 8-connected components of the mask. Components smaller than
   `--min-component-px` (default 8) are dropped: they are the thin dashed red lines and the
   `iZurvive.com` watermark, which are drawn in a different red (`(142, 54, 32)` + 1 px cores)
   and are not zone borders.
3. **Circle fitting.** For each component three seeds are tried: an algebraic (Kasa) least
   squares fit, a circumcircle through the three most spread-out points (stable for short,
   thick arcs), and RANSAC. Each is refined on the stroke *centreline* (per-angle-bin
   centroids, bins of ≈4 px of arc) and the best score wins. A component that a single circle
   cannot explain (arcs of several circles touching or crossing) is split with RANSAC; the
   accepted inliers are removed and the remainder is fitted again. Duplicate fits are merged
   (centre within 3 px, radius within 3.5 px), and a second pass re-groups leftover fragments
   (stroke pieces split off by a later zone's fill, or a circle cut by the border) before
   giving up on them.
4. **Validation.** Every candidate must have enough support (`--min-arc-px`), cover at least
   `--min-span-deg` of arc (a circle cut by the image border qualifies: the missing part is
   outside the picture), and be *circular*: the RMS deviation of its centreline must stay
   below 1 px. That last test is what rejects a straight red bar or a polygon corner, which
   any huge circle can otherwise "fit". Candidates whose world centre or radius would break
   the §4 schema bounds (centre outside `[-1000, worldSize+1000]`, radius outside
   `(0, 5000]`) are converted to a polygon of the visible part of the disc, never dropped.
5. **Fallback.** Red fragments no circle explains (≥ `--leftover-min-px`, grouped with their
   neighbours) are traced (Moore boundary following), simplified (Douglas-Peucker, ≤512
   vertices) and emitted as `polygon` zones; the report names each one. This is the PLAN §8
   fallback, not the normal path.
6. **Output.** `version: 1`, `world`, zones with ids `z001…` ordered by world x then z,
   `name` `"Circle N"` / `"Polygon N"`, `enabled: true`. Only `circle` and `polygon` shapes
   are produced (polylines are never generated from a capture). The document is validated with
   the same rules the server applies before anything is written.

Pixel → world uses pixel centres:

    x = (u + 0.5) * S / W
    z = S - (v + 0.5) * S / H

with `S = --world-size`, `W`/`H` the image size. `--gcp points.json` (or `.csv`, 4 columns
`u v x z`) fits a full affine mapping instead, and its RMS residual is printed in the report.

Radii are measured on the fitted centreline, so a zone's radius is the radius of the drawn
line's middle, not of its outer edge.

## Metrics in the report

Computed by rasterising the accepted shapes back onto the capture grid:

| Metric | Definition | Target |
|---|---|---|
| stroke coverage | pure-red stroke pixels inside the rasterised bands (radius + half stroke + 1.5 px) | ≥ 99.5 % |
| red-coverage | stroke ∪ fill pixels inside those bands | ≥ 99.5 % |
| area added | un-tinted interior / measurable interior, over every disc with a measurable interior | ≤ 2 % |

**Fill vs. base map.** The translucent fill is a dark red tint composited over the base map,
so it has no single RGB value. It is segmented by red dominance (`r - max(g,b)` in
`[15, 150)`) plus a blue/green guard (`b ≤ 0.75·g`, which keeps grey town blocks, roads and
labels out) and by *enclosure*: a fill pixel must be sealed inside a drawn stroke. The
enclosure test is what separates the drawing from base-map terrain in the same colour family
(the sea and the mountains are brown too). Residual pixels of that colour family outside the
drawings are reported separately (`tinted pixels outside the drawn shapes`) instead of being
counted as drawing. The map's water body is detected as the darker sub-band of the same brown
family that touches the image border; the capture draws the water layer above the fill, so
zones sitting over the sea have no measurable fill and are excluded from the fill and area
numbers (their stroke is still verified, and the report says how many there are).

`area added` is per disc: the interior (inside the inner edge of the stroke) is classified as
tinted fill, un-tinted terrain, or neither (bright sand, town blocks, water, antialiasing).
Circles whose interior is mostly water, or too small to have an interior at all (tiny circles
are all stroke), are excluded and counted separately. Overlapping zones composite their fills,
so the tint gets darker where shapes overlap — hence a dominance band rather than an exact
colour.

## Tests

```
python -m pytest tools/map2zones/tests -q
```

Every test builds its own synthetic image (`numpy`/`PIL`); no test reads the real capture.
Covered: single disc (centre/radius ≤ 1 px), fill, two disjoint circles, overlapping circles,
circle cut by the image border, fragmented arcs of one circle merging, tiny circle, no red,
dashed red marks rejected, straight bar rejected, polygon fallback, an off-map centre turning
into a polygon, metrics high for a clean fit and *low* when a circle is missing, world mapping
(pixel centres, z flip, GCP affine), id ordering, schema validation, the overlay drawing
(centre *and* radius in the right place), and the CLI end to end (JSON + overlay + report +
crops).

## Notes / limitations

- Only circles and (as a fallback) polygons are produced; polylines in a capture are not
  converted.
- Dashed/dotted red decoration drawn in a lighter red is intentionally ignored: it is not a
  zone border in the owner's capture.
- The centreline radius is what a circle zone means; if a drawing's stroke is very wide the
  world radius is the middle of the band, which is the closest a single circle can get.
- Off-map circle centres are allowed by the schema only within 1000 m of the map; anything
  further becomes a polygon of the visible part.
- A capture that renders water or bright features exactly in the fill tint defeats the colour
  rule; the report then shows a low red-coverage, which is the signal to tune `fill_dom` /
  `tint_max_bg`.
