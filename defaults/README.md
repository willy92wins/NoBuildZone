# defaults

`defaults/zones_chernarusplus.json` is produced by the `map2zones` branch and is
not part of this implementation branch. The mod reads it as the packaged
fallback when a world has no profile zone file yet:

    NoBuildZone/defaults/zones_<world>.json

If the file is absent, the server logs a warning and writes an empty
`$profile:NoBuildZone/zones_<world>.json`.
