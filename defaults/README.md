# defaults

Packaged default zone files, one per world: `zones_<world>.json` (schema in
`docs/PLAN.md` §4). The mod reads it as the fallback when a world has no
profile zone file yet:

    NoBuildZone/defaults/zones_<world>.json

On first start the server copies it to `$profile:NoBuildZone/zones_<world>.json`
and uses the profile copy from then on. If no default exists for the world, the
server logs a warning and writes an empty profile file.

`zones_chernarusplus.json` covers only the coast and the islands: two polygons,
`coast_south` and `coast_east`, that overlap by 200 m around z = 4000. Each one
runs along the inland edge of the coastal band in straight segments and closes
along the map edge, so all sea and islands are inside. The band itself is the
union of the coastal circles that `tools/map2zones` extracted from a zone map
capture. The inland circles of that capture are not used.

The coast is split in two so each polygon's bounding box stays under
`MAX_CELLS_PER_SHAPE` and is indexed in the grid.

A server that already seeded `$profile:NoBuildZone/zones_chernarusplus.json`
keeps that copy. Delete it to pick up a new default.
