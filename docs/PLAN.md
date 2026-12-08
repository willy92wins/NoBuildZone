# NoBuildZone — implementation plan (v1)

Target: DayZ 1.30, dedicated multiplayer server, mod loaded on client and server (`-mod`).
Vanilla line references below are relative to the vanilla `scripts` tree (`P:\scripts` on the dev box) and were checked against the 1.30 source on 2026-12-08.
Tags: **[EXACT]** = signature/line read in vanilla; **[DESIGN]** = our decision, free to implement differently if the behaviour is the same.

This plan is the result of a five-lane design review (Claude Opus, GPT Sol, Muse, Gemini Neon, DeepSeek) arbitrated against the vanilla source, plus scope corrections from the owner.

## 1. Scope

Inside a no-build zone the following is **blocked**:

| What | Path |
|---|---|
| Deploying base-building kits (fence, watchtower, flag, any modded `KitBase`) | deploy actions |
| Deploying tents (`TentBase` items) | deploy actions |
| Building any new part on a construction (tool or by hand) | `ConstructionBase.CanBuildPartEx` + build actions |
| 1.30 map-building rebuilding by players (`Rebuilding`) | same as above (flag `blockRebuilding`) |
| Mounting barbed wire | `ActionMountBarbedWire` |

Everything else is **allowed**, explicitly including: barrels, wooden crates and sea chests (`DeployableContainer_Base`), power generator (`PowerGeneratorBase`), fridge, battery charger, cable reel, fireplaces/ovens/stone circles (`FireplaceBase`), all traps and placed explosives (`TrapBase`, `TrapSpawnBase`, `ExplosivesBase`), garden plots including greenhouse/polytunnel plots (`GardenBase`), buried stashes, the improvised shelter (`ShelterKit`, `ShelterSite`, `ShelterBase`), dropping items, dismantling, destroying, packing.

Existing constructions inside a new zone are **grandfathered**: never deleted, damaged or changed; they just cannot be extended (no new parts, no barbed wire). Dismantle/destroy keep working.

Class rule **[DESIGN]**: the decision is made on the class of the object that would be created — the item being deployed, or the hologram projection entity, or the construction's parent entity — never on the action class (vanilla `Fence`/`Watchtower` also register `ActionPlaceObject`, `fence.c:895`, `watchtower.c:571`; garden plots are dug through an `ActionDeployObject` child, `actiondiggardenplot.c:9`, whose projection is `GardenPlotPlacing`, `gardenplot.c:180`).

Settings (see §4) hold two class lists, resolved once at load to `typename`s and tested with `IsInherited`:
- `blockedTypes` default `["KitBase", "TentBase", "BaseBuildingBase"]`
- `allowedTypes` default `["ShelterKit", "ShelterSite", "ShelterBase", "DeployableContainer_Base", "PowerGeneratorBase", "Refridgerator", "BatteryCharger", "CableReel", "FireplaceBase", "TrapBase", "TrapSpawnBase", "ExplosivesBase", "GardenBase"]`

An object is subject to the zone check iff it inherits from some `blockedTypes` entry and from no `allowedTypes` entry. Unknown class names in the lists are logged and ignored.
Any `ItemBase` whose `IsBasebuildingKit()` returns true is also subject (unless listed in `allowedTypes`), so modded kits that do not inherit `KitBase` are covered — e.g. SimpleGroup's `LFPG_FlagKit_T1` (`extends ItemBase`, overrides `IsBasebuildingKit()` → true). Owner decision 2026-12-08: territory flags are blocked inside zones like any construction.

## 2. Repo layout [DESIGN]

Same structure as a standard DayZ script mod: `$PBOPREFIX$` (`NoBuildZone`), `config.cpp` (`CfgPatches` requiring `DZ_Data`, `DZ_Scripts`; `CfgMods` registering `3_Game`, `4_World`, `5_Mission`), `mod.cpp`, `scripts/3_Game`, `scripts/4_World`, `scripts/5_Mission`, `defaults/zones_chernarusplus.json`, `tools/map2zones/`, `tests/`.

All classes and globals are prefixed `NBZ_`. No static members added to `modded class`es (put statics in own classes). `CallLater` targets are global functions or own-class methods.

## 3. Geometry and index (server and client) [DESIGN]

Shapes, all in world X/Z metres, Y ignored, boundary counts as inside, zones are a union:
- `circle`: `center [x,z]`, `radius`.
- `polyline`: `points [[x,z],…]` (≥2), `width` = full width; each segment is a capsule (round caps).
- `polygon`: `points` (≥3), implicitly closed; test with `Math2D.IsPointInPolygon` **[EXACT `1_core/proto/enmath2d.c:35`]** on a flattened `array<float>` plus an explicit edge-distance test so the boundary counts as inside.

Index: uniform grid over the world (cell size from settings, default 128 m; world size from `GetGame().GetWorld().GetWorldSize()`), each cell holds the indices of shapes whose AABB touches it (capsules indexed per segment). Query = cell lookup → AABB filter → exact test → return on first hit. Empty cell = O(1). No per-frame or global ticks anywhere: queries only happen while somebody is placing or building.

Public API for third-party adapters: `bool NBZ_IsBlocked(vector pos)` (global function, server authoritative, client uses its mirror).

Build a new index off to the side and swap the reference when complete (never mutate the index being queried).

## 4. Files on disk, schema, failure policy

Server profile dir `$profile:NoBuildZone/`:
- `zones_<worldname>.json` — zones.
- `settings.json` — options and admin list.

`zones_<world>.json` **[DESIGN]** (flat class for `JsonFileLoader`; unused fields per shape stay at defaults and are ignored):

```json
{
  "version": 1,
  "world": "chernarusplus",
  "zones": [
    { "id": "z001", "name": "Example circle", "enabled": true, "shape": "circle",
      "center": [4200.0, 7600.0], "radius": 100.0 },
    { "id": "z002", "name": "Example road", "enabled": true, "shape": "polyline",
      "points": [[4300.0, 7600.0], [4410.0, 7680.0]], "width": 18.0 },
    { "id": "z003", "name": "Example area", "enabled": true, "shape": "polygon",
      "points": [[4520.0, 7700.0], [4680.0, 7700.0], [4600.0, 7840.0]] }
  ]
}
```

Nested `[[x,z],…]` arrays are the same form vanilla deserialises for player restricted areas (`3_game/cfgplayerrestrictedareajsondata.c`).

Validation rejects the **whole file** (never load half of it): `version` must be 1 (higher = unknown semantics), `world` must equal the running world, ids unique 1–64 chars, finite coordinates within `[-1000, worldSize+1000]`, `radius` and `width` in `(0, 5000]`, polygon ≥3 points and non-zero area, polyline ≥2 points with non-zero segments, ≤512 vertices per zone, ≤2000 zones. Do not trust serializer defaults for missing fields: check them explicitly.

`settings.json` **[DESIGN]**: `version`, `admins` (array of Steam64 ids, `PlayerIdentity.GetPlainId()`), `blockedTypes`, `allowedTypes`, `blockRebuilding` (true), `blockBarbedWire` (true), `footprintCorners` (true), `gridCellMeters` (128), `notifyPlayers` (true), `onLoadError` (`"block"` | `"open"`, default `"block"`).

Failure policy:

| Case | Behaviour |
|---|---|
| zones file missing | copy the packaged default for this world (`NoBuildZone/defaults/zones_<world>.json`) to the profile and load it; no default for this world → write `{"version":1,"world":…,"zones":[]}` and run with no zones (WARN) |
| zones file corrupt / unknown version / invalid zone | **do not overwrite it**; ERROR in RPT every boot; load `zones_<world>.json.bak` (last good file written by the mod); no valid `.bak` → `onLoadError` (`"block"` = every subject operation is denied server-side, with a player message; `"open"` = no zones) |
| reload fails while a good revision is active | keep the active revision |
| settings missing | write defaults |
| client has no zones yet | client does not block (UX only); server decides |
| manager missing on server when a gate is hit | deny |

Reading the packaged default from the PBO path with `JsonFileLoader` must be tested on a dedicated server; fallback if it does not work: a generated `.c` that builds the default with `Insert` calls.

Save (admin edits): write `…json.tmp`, re-read and validate it, copy current file to `.bak`, replace, re-read final file, then publish the new revision.

## 5. Blocking hooks

Server is the authority; client only tints the hologram and hides actions. Every override calls `super` exactly once on the allowed path; denials return `false` or return before `super` in finish handlers, so the result composes as AND with other mods (e.g. SimpleGroup) in any load order.

| # | Vanilla method [EXACT] | Side | Behaviour [DESIGN] |
|---|---|---|---|
| H1 | `Hologram.EvaluateCollision(ItemBase action_item = null)` `4_world/classes/hologram.c:432` | client (+server harmless) | after `super`, compute `m_NBZ_Blocked`: subject class (§1) of the projection/item, and centre `GetProjectionPosition()` (`:1494`) plus, if `footprintCorners`, the 4 corners `m_Projection.CoordToParent(GetLeft/RightClose/FarProjectionVector())` (`:914-917`) tested with `NBZ_IsBlocked`. Cache by (position moved < 0.1 m, rotation unchanged, zone revision unchanged). |
| H2 | `Hologram.IsColliding()` `hologram.c:1373` | client | `return super.IsColliding() \|\| m_NBZ_Blocked;`. Do **not** override `SetIsColliding`: `m_IsColliding` is only read in this getter (`:1375`), so this is immune to other mods calling `SetIsColliding(false)` (SimpleGroup does) and to load order. |
| H3 | `ActionDeployObject.ActionCondition(PlayerBase, ActionTarget, ItemBase)` `…/deployactions/actiondeployobject.c:35` | client | if placing locally and the local hologram has `m_NBZ_Blocked` → `false`; else `super`. |
| H4 | `ActionDeployObject.ActionConditionContinue(ActionData)` `actiondeployobject.c:55` | server | if subject and the server-side position (see H5) is blocked → `false`; else `super`. |
| H5 | `ActionDeployBase.OnFinishProgressServer(ActionData)` `…/deployactions/actiondeploybase.c:70` | server | **final gate.** Compute the position exactly as vanilla will use it: `ActionUsesHologram()` → `PlaceObjectActionData.m_Position`, also check the server hologram projection (`GetHologramServer()`) centre/corners if present; otherwise player position + direction × `POSITION_OFFSET` (`:86-121`). Decide on our own (do not read `IsColliding()`: the server only re-evaluates collision when `IsMultiplayer()`, `:94`). Blocked → notify player, return **before** `super`. `m_AlreadyPlaced` stays false so `ActionDeployObject.OnEndServer` (`actiondeployobject.c:213-234`) does not delete the kit. |
| H6 | `ActionDeployObject.OnFinishProgressServer(ActionData)` `actiondeployobject.c:167` | server | same check before `super`, only to avoid the deploy sound/effects (`:171-174`) on a denied placement. |
| H7 | `ConstructionBase.CanBuildPartEx(string partName, ConstructionPartBuildData data)` `4_world/classes/constructionbase.c:659` | client+server | `bool ok = super.CanBuildPartEx(partName, data);` then if `m_EntityParent` (`:53`) is subject (§1; `Rebuilding` only if `blockRebuilding`) and its position is blocked → OR `EConstructionInfoCategories.PART_CONFLICTED` into `data.m_FailureReasonsMask` (must be **after** `super`, which resets it at `:661`) and return `false`. Covers tool and hand building and the variant list: `CanBuildPart` forwards here (`:651-655`), called from `actionbuildpart.c:133,162,469` and `constructionbase.c:771`. |
| H8 | `ActionBuildPart.OnFinishProgressServer(ActionData)` `…/continuous/actionbuildpart.c:150` | server | explicit pre-check before `super` (target object position), so DIAG instant-build overrides of `canBuild` (`:134-137`, `:163-166`) or third-party subclasses cannot bypass. |
| H9 | `ActionBuildPartHandsGeneric.ActionCondition` `actionbuildpart.c:416`, `ActionConditionContinue` `:459` | client / server | these do not call `super` in vanilla; add our check, then `super`. |
| H10 | `Construction.BuildPartServerEx(Man player, string part_name, int action_id)` `4_world/classes/basebuilding/construction.c:52`; `Rebuilding.BuildPartServerEx` `4_world/classes/rebuilding/rebuilding.c:32` | server | backstop for direct calls from other mods: if `player != null` and blocked → return **before** `super` (never hook the base `ConstructionBase.BuildPartServerEx`). `player == null` (map rebuilding spawner) → untouched. |
| H11 | `ActionMountBarbedWire.ActionCondition` `…/continuous/actionmountbarbedwire.c:41`, `OnFinishProgressServer` `:131` | client / server | if `blockBarbedWire` and target construction position is blocked → deny / return before `super`. |

Not hooked on purpose: `ActionBuildShelter` (`[Obsolete("1.30: driven by ActionBuildPart")]` at `actionbuildshelter.c:1`, not registered anywhere), `EntityAI.CanBePlaced` (overridden without `super` by `TentBase`, `FireplaceBase`, `GardenPlot`, `TrapBase`), `Hologram.IsPlacementPermitted` (can be disabled through `CfgGameplay`), garden/stash/trap/fireplace actions (allowed).

Player feedback: throttled (≥2 s) notification "No building allowed here" (stringtable key `STR_NBZ_DENIED`).

## 6. Client sync [DESIGN]

- Own RPC range `78421000–78421099` (no collision in vanilla; SimpleGroup uses `74521600–74521699`).
- Receive in `modded class PlayerBase` `OnRPC(PlayerIdentity sender, int rpc_type, ParamsReadContext ctx)`: `super` first, then dispatch only our range. Check every `ctx.Read`.
- Server sends a full snapshot from `MissionServer.OnClientReadyEvent(PlayerIdentity, PlayerBase)` **[EXACT `5_mission/mission/missionserver.c:619`]** and `OnClientReconnectEvent` (`:653`), and broadcasts after each published admin change.
- Snapshot = `BEGIN(protocol, world, revision, chunkCount)`, `CHUNK(revision, index, zones…)` (≤32 zones / ≤8 KB each), `END(revision, zoneCount)`. Client assembles, validates counts, builds its index, swaps on `END`; stale revisions are dropped.
- Client without data asks once via `C2S_REQUEST_SYNC` (throttled to 1 per 5 s) when it starts placing.

## 7. Admin API (for the later in-game UI)

- C2S: `UPSERT(zone)`, `REMOVE(id)`, `RELOAD`, `LIST`. S2C: `RESULT(requestId, ok, message, revision)`.
- Server only; `sender` must be non-null and its `GetPlainId()` in `settings.admins`. Missing/empty list = nobody can edit (fail-closed). Validate permission before parsing geometry; size and rate limits (≤16 KB per request, ≥500 ms between requests per identity).
- Each accepted change: validate → build candidate index → save (§4) → publish revision → broadcast.
- Test consumer until the UI exists: admin chat commands `/nbz circle <radius>` (at player position), `/nbz rm <id>`, `/nbz reload`, `/nbz list`. Verify first which chat hook actually receives local chat on the server; if none is viable, use a Diag-only test script instead and say so.

## 8. Capture → JSON tool (`tools/map2zones/`, Python 3.10+, numpy, scipy, pillow — no OpenCV)

Input: a full-map export of Chernarus (e.g. 8192×8192 px, north up, covering exactly 0–15360 m) with zones drawn as red circles (pure red stroke ≈ `(254,0,0)`, translucent red fill). The source image is third-party and is **not** committed; the tool takes it as an argument.

- Pixel → world: `x = (u+0.5)·S/W`, `z = S − (v+0.5)·S/H` (S = world size). Optional `--gcp` file with ≥3 control points for an affine fit with RMS residual report.
- Extract the pure-red stroke mask; fit circles to stroke arcs (RANSAC / least squares), including circles whose centres lie off-map or under other circles (only an arc visible). Very small circles (few px radius) are kept. Where no circle fits within tolerance, fall back to a polygon of that red region and report it.
- Output: `zones_<world>.json` (schema §4, ids `z001…`, sorted), an overlay PNG with the fitted shapes drawn over the input, and a report (count, radius stats, per-shape fit residual, red-coverage %, area added %).
- Tests (`pytest`): synthetic images — single disc at known centre/radius (error ≤1 px), overlapping circles, circle cut by the image edge, tiny circle, image with no red → 0 zones, polygon fallback.

## 9. Default Chernarus file

Run the tool on the owner's capture, owner approves the overlay, commit `defaults/zones_chernarusplus.json` (circles). Acceptance targets: ≥99.5 % of red pixels covered, ≤2 % area added.

## 10. Performance budget (targets, measured in phase tests)

- Query: ≤3 µs far from zones, ≤50 µs worst case (dense cell, polygon edge).
- Client: queries only while a hologram is active, cached; server: only during continue/finish of subject actions. Zero cost with nobody building.
- Memory < 1 MB per process; full sync ≈ 8 B/vertex + ~40 B/zone, once per connection.
- Measure: Diag self-test command that runs 10 000 random queries + 10 000 near boundaries and logs total ms and µs/query; sync logs bytes; load logs ms.

## 11. Acceptance (in-game, DayZDiag + dayz-mcp, test zone `circle r=50`)

Without DIAG instant-build. For each: inside → denied (no entity created, kit/materials/tool intact, server log `NBZ deny …`), 100 m outside → allowed.

1. `FenceKit`, `WatchtowerKit`, a tent: denied inside, allowed outside; hologram red inside.
2. Kit centre outside, a corner inside → denied (`footprintCorners`).
3. Barrel, wooden crate, generator, fireplace, bear trap, claymore, garden plot (shovel), stash, shelter kit + shelter build: **allowed** inside.
4. Existing `Fence` inside with materials: build part (hammer) not offered / denied; by-hand part denied; dismantle allowed; barbed wire mount denied.
5. With SimpleGroup loaded (both load orders): flag kit inside zone denied; outside, SimpleGroup rules unchanged.
6. Client joins late / reconnects: hologram red inside without relog; admin `/nbz circle 80` → second client blocked at new zone without reconnect; non-admin denied, file hash unchanged.
7. Corrupt zones file → `.bak` loaded, corrupt file untouched; no `.bak` → all subject operations denied with message.

## 12. Notes

- Grandfathering only; no auto-delete. An admin `LIST`/audit that logs constructions inside zones is optional.
- Third-party mods (Expansion, BaseBuildingPlus…) are covered when their actions inherit the hooked vanilla classes and call `super`, or their constructions derive from `ConstructionBase`. Otherwise use `NBZ_IsBlocked` in a small adapter.
