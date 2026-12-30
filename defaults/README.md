# defaults

Packaged default zone files, one per world: `zones_<world>.json` (schema in [the plan](../docs/PLAN.md) section 4), at `NoBuildZone/defaults/zones_<world>.json` in the PBO. The mod reads a packaged default only as a startup fallback when the world's live profile zone file is absent.

Startup behavior (`LoadZonesInitial`):

- Live profile file missing, valid `.bak` present: the `.bak` is validated and copied to the live path. If that copy fails, the valid backup is used in memory for the session and the server does not proceed to the packaged default.
- Live file missing, no valid `.bak`: the mod tries the packaged default, then logs a warning and attempts to create an empty profile file if the default is missing or unreadable.
- Live file present but invalid or unreadable: the mod does not overwrite it; it tries the `.bak` and loads it if valid. If no valid backup exists, the in-memory zone set is empty and the configured `onLoadError` applies: `open` leaves zones unenforced; `block` (or any other value) denies every subject operation.

A server that already seeded `$profile:NoBuildZone/zones_<world>.json` keeps that copy. Deleting it is not a safe update: it can lose customized zones, and a valid `.bak` takes priority, so deletion does not reliably seed a new packaged default. To adopt changed packaged defaults, preserve and back up the existing profile zones file and backup, incorporate the new zone changes into a copy of the existing JSON, validate that copy in isolation, and load it to confirm the expected zone count and acceptance before replacing the live file. Keep the prior file as a backup.

Packaged defaults copied from the PBO are not verified native here. Check them on a dedicated server before shipping; if the engine refuses PBO files and no valid live file or backup is available, the mod logs a warning and attempts to write an empty profile zone file. Confirm the expected zone count or backup-recovery evidence in the server RPT and exercise the [acceptance tests](../docs/TESTING.md) in an isolated client/server setup before relying on the zones. The generated-`.c` fallback in §4 is not implemented.

`zones_chernarusplus.json` covers only the coast and the islands: two polygons, `coast_south` and `coast_east`, overlapping by 200 m around z = 4000. Each runs along the inland edge of the coastal band in straight segments and closes along the map edge, so all sea and islands are inside. The band is the union of the coastal circles that `tools/map2zones` extracted from a zone map capture; the inland circles of that capture are not used. The coast is split into two so each polygon's bounding box stays under `MAX_CELLS_PER_SHAPE` and is indexed in the grid.
