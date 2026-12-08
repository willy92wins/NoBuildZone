# Acceptance testing — PLAN §11

Everything below is executed in game with `DayZDiag_x64.exe` (client and server)
and `-filePatching`; no DIAG instant-build. The mod must be loaded on both ends.
Server runtime: `.server/<instance>/server-profiles/`; the mod profile dir is
`NoBuildZone/` inside it.

## 0. Setup

1. Start the server once with an empty profile. Expected RPT lines:
   - `[NoBuildZone] packaged default not readable at NoBuildZone/defaults/zones_chernarusplus.json`
     (when the map2zones default is not packed) or
     `[NoBuildZone] seeded zones file from packaged default ...`
   - `[NoBuildZone] zones loaded: N zones, revision 1, X ms` **or**
     `[NoBuildZone] zones file missing ... creating an empty zone file`
   - `[NoBuildZone] manager ready: world=chernarusplus revision=1 blockAll=false`
2. Add your Steam64 to `NoBuildZone/settings.json` → `admins`. Restart.
3. Join, stand on flat ground at a known coordinate (e.g. `7500 0 7500`), type
   in chat: `/nbz circle 50`. Expected chat reply:
   `NBZ: saved auto1, revision 2`. Server RPT:
   `[NoBuildZone] zone upserted: auto1, revision 2`.
4. `NoBuildZone/zones_chernarusplus.json` exists and contains `auto1`, a circle
   at the admin's position with `radius: 50`.

All "inside" tests use that circle; "outside" is 100 m away from its edge.

## 1. Kits and tents

| Step | Expected |
|---|---|
| Inside: place `FenceKit` (deploy action) | Hologram red (`_undeployable.rvmat`), no Fence entity, kit still in hands/inventory. RPT `NBZ deny deploy-...`. Chat `No building allowed here` (throttled ≥2 s). |
| Inside: place `WatchtowerKit` | Same as FenceKit. |
| Inside: pitch a `MediumTent` (or `LargeTent`) | Same; tent item not consumed. |
| 100 m outside: same three | Entity created normally, no deny line. |

## 2. Footprint corners

1. Place the kit so its centre is outside the circle but one footprint corner is
   inside (use a 50 m circle and a watchtower; `footprintCorners: true`).
2. Expected: denied exactly as §1; hologram red. With
   `footprintCorners: false` in settings and a restart, the same placement is
   allowed (centre outside).

## 3. Allowed objects inside the zone

Spawn each with the admin tools (or `/nbz`-free debug spawn; DIAG instant-build
is not used for building):

| Item | Expected |
|---|---|
| `Barrel_Blue` (or any `Barrel_ColorBase`) | Deployed inside, no deny. |
| `WoodenCrate` | Deployed inside, no deny. |
| `PowerGenerator` | Deployed inside, no deny. |
| `Fireplace` | Placed inside, no deny. |
| `BearTrap` | Placed inside, no deny. |
| `ClaymoreMine` | Placed inside, no deny. |
| `GardenPlot` (dig with `Shovel`) | Plot created inside, no deny. |
| `ShelterKit` + shelter build | Kit placed and shelter parts built inside, no deny. |
| Buried stash (shovel) | Created inside, no deny. |
| Drop an item on the ground | Allowed. |

Any deny line for these is a regression.

## 4. Existing construction inside the zone

1. Build a `Fence` outside the zone, walk it inside (or build before adding the
   zone), then add the zone over it.
2. Expected:
   - `Fence` is not deleted or damaged.
   - Hammer on the fence: no build-part action offered / denied. Client variant
     list hides the part (`CanBuildPartEx` returns false with
     `PART_CONFLICTED`). Server RPT `NBZ deny build-part-finish` if forced.
   - By-hand part (no tool) also denied.
   - Dismantle part and full dismantle still work.
   - `BarbedWire` mount on the fence denied; RPT `NBZ deny barbed-wire-finish`.
3. Set `blockBarbedWire: false`, restart: barbed wire mounting allowed, parts
   still denied.

## 5. SimpleGroup coexistence

Load `@SimpleGroup` and `@NoBuildZone` in both orders.

- Flag kit inside the NBZ zone: denied by NBZ with the NBZ message.
- Outside the NBZ zone, SimpleGroup territory rules behave exactly as without
  NBZ (no NBZ deny lines, no hologram tint).
- No script errors in RPT from either mod.

## 6. Client sync

| Step | Expected |
|---|---|
| Client joins after the zone exists | Hologram red inside without relog. RPT client: `[NoBuildZone] client zones synced: 1 zones, revision 2`. |
| Admin `/nbz circle 80` at a new spot | Second client blocked at the new zone without reconnect (broadcast). Revision increments in both RPTs. |
| Non-admin types `/nbz circle 10` | Chat `NBZ error: not an admin`. `zones_chernarusplus.json` SHA-256 unchanged. |
| Non-admin `/nbz list` | `NBZ error: not an admin`; no zone data returned. |
| Client disconnects and reconnects | Hologram still red inside; no relog needed. |
| Server restarts | Client reconnects, snapshot is accepted even though revision restarted at 1. |

## 7. Corrupt zone file and failure policy

1. Stop server. Copy `zones_chernarusplus.json` to
   `zones_chernarusplus.json.bak` (valid), then replace the main file with
   `{"version":1,"world":"chernarusplus","zones":[{ "id":"" }]}`.
2. Start. Expected:
   - RPT `[NoBuildZone][ERROR] validation failed for ...`
   - RPT `[NoBuildZone][WARN] loaded last good backup ...`
   - Main file byte-identical to the corrupt version (mod did not overwrite).
   - Zone still enforced from the backup.
3. Stop. Delete `.bak`, keep the corrupt file, start. Expected:
   - RPT `no valid zones or backup; onLoadError=block so every subject operation is denied`
   - `FenceKit`/tent/part/barbed wire denied everywhere with the chat message.
   - Barrels, crates, generator, fireplace, traps, garden plots still allowed.
4. Set `"onLoadError": "open"` in `settings.json`, restart: every subject
   operation allowed, RPT WARN `... onLoadError=open so no zones are enforced`.

## 8. Performance self-test (PLAN §10)

As admin: `/nbz selftest`. Expected chat reply and RPT line:

```
[NoBuildZone] NBZ selftest: selftest random=...ms (...us/q, ... hits), boundary=...ms (...us/q, ... hits)
```

Targets: random (far from zones) ≤3 µs/query; boundary ≤50 µs/query. The chunk
and load logs (`zones loaded: ... X ms`, `client zones synced: ...`) give the
sync/load numbers.

## Log lines to grep

- `[NoBuildZone] NBZ deny deploy-finish`
- `[NoBuildZone] NBZ deny deploy-continue`
- `[NoBuildZone] NBZ deny build-part-finish`
- `[NoBuildZone] NBZ deny construction-build-backstop`
- `[NoBuildZone] NBZ deny rebuilding-build-backstop`
- `[NoBuildZone] NBZ deny barbed-wire-finish`
- `[NoBuildZone] zones loaded:`
- `[NoBuildZone] zones reloaded:`
- `[NoBuildZone] client zones synced:`
- `[NoBuildZone][ERROR]` / `[NoBuildZone][WARN]` for the failure policy
