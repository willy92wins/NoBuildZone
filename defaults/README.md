# defaults

Packaged default zone files, one per world: `zones_<world>.json` (schema in
`docs/PLAN.md` §4). The mod reads it as the fallback when a world has no
profile zone file yet:

    NoBuildZone/defaults/zones_<world>.json

On first start the server copies it to `$profile:NoBuildZone/zones_<world>.json`
and uses the profile copy from then on. If no default exists for the world, the
server logs a warning and writes an empty profile file.

`zones_chernarusplus.json` is generated with `tools/map2zones` from a zone map
capture (68 zones: 67 circles and 1 polygon on the southern map edge).
