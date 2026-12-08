# Implementation notes — NoBuildZone (impl/mod)

## Vanilla verification (DayZ 1.30, `P:\scripts`)

Every override signature and every position used by a hook was read from the
vanilla tree on 2026-12-08:

| Hook | Vanilla source |
|---|---|
| `Hologram.EvaluateCollision(ItemBase action_item = null)` | `4_world/classes/hologram.c:432` |
| `Hologram.IsColliding()` (reads `m_IsColliding` only) | `4_world/classes/hologram.c:1373-1376` |
| `Hologram.GetProjectionPosition()` | `4_world/classes/hologram.c:1494` |
| Corner vectors `GetLeft/Right/Close/FarProjectionVector` | `4_world/classes/hologram.c:1089-1123` |
| `ActionDeployObject.ActionCondition` / `ActionConditionContinue` | `.../deployactions/actiondeployobject.c:35`, `:55` |
| `ActionDeployObject.OnFinishProgressServer` | `actiondeployobject.c:167` |
| `ActionDeployBase.OnFinishProgressServer`, `POSITION_OFFSET` | `actiondeploybase.c:70`, `:21` |
| `ActionDeployBase.WriteToContext/ReadFromContext` transmits `m_Position` | `actiondeployobject.c:255-305` |
| `ConstructionBase.CanBuildPartEx` (mask reset in the first line) | `4_world/classes/constructionbase.c:659-661` |
| `ActionBuildPart.OnFinishProgressServer` | `.../continuous/actionbuildpart.c:150` |
| `ActionBuildPartHandsGeneric.ActionCondition` / `ActionConditionContinue` | `actionbuildpart.c:416`, `:459` |
| `Construction.BuildPartServerEx` | `4_world/classes/basebuilding/construction.c:52` |
| `Rebuilding.BuildPartServerEx` | `4_world/classes/rebuilding/rebuilding.c:32` |
| `ActionMountBarbedWire.ActionCondition` / `OnFinishProgressServer` | `.../continuous/actionmountbarbedwire.c:41`, `:131` |
| `MissionServer.OnClientReadyEvent` / `OnClientReconnectEvent` | `5_mission/mission/missionserver.c:619`, `:653` |
| `PlayerBase.OnRPC(PlayerIdentity, int, ParamsReadContext)` | `4_world/entities/manbase/playerbase.c:5732` |
| `JsonFileLoader<T>.LoadFile` / `SaveFile` / `MakeData` (bool variant) | `3_game/tools/jsonfileloader.c:9`, `:52`, `:96` |
| `Math2D.IsPointInPolygon(array<float>, x, y)` | `1_core/proto/enmath2d.c:35` |
| `Rebuilding : ConstructionBase` (not `BaseBuildingBase`) | `4_world/classes/rebuilding/rebuilding.c:1` |
| `ShelterBase : TentBase`, `ShelterKit : KitBase` (allowed-list precedence) | `4_world/entities/itembase/tentbase/shelter.c:1`, `shelterkit.c:1` |

No vanilla contradiction to PLAN.md was found. Two DESIGN clarifications are
listed below.

## Design decisions not spelled out in PLAN.md

1. **Snapshot `BEGIN` also carries `blockAll` and the server settings**
   (`blockedTypes`, `allowedTypes`, flags, `gridCellMeters`). The client cannot
   decide whether an object is subject (§1) from zones alone, and the plan
   requires the client to tint the hologram. Wire protocol is still version 1;
   the chunk layout is unchanged.
2. **`Rebuilding` is handled explicitly.** It derives from `ConstructionBase`,
   not `BaseBuildingBase`, so the default `blockedTypes` would never match it.
   `NBZ_ZoneManager.IsSubjectObject` and `NBZ_ClientCache.IsSubjectObject`
   return `blockRebuilding` for `IsInherited(Rebuilding)` before consulting the
   lists. This is what makes the §1 `blockRebuilding` row work.
3. **Zone `name` is capped at 128 chars** (PLAN only caps `id`). This bounds the
   RPC chunk estimate and the chat `LIST` output. Files with a longer name are
   rejected as a whole.
4. **Manager block-all (`onLoadError: "block"`)** denies only subject
   operations. Allowed classes (barrels, crates, generator, fireplace, traps,
   garden plots, shelter) stay allowed, as required by §4/§11.7.
5. **H9 ordering.** `ActionBuildPartHandsGeneric` does not call `super` in
   vanilla. Our override calls `super` first (modded `super` reaches the
   original hands-generic body), then applies the zone check. This preserves
   all vanilla conditions, including the DIAG fast-construction override.
6. **Chat test consumer.** Vanilla has no server-side hook for local chat: the
   text is sent with native `CGame.ChatPlayer` and the server never sees it as
   script data. The consumer is therefore client-side in
   `ChatInputMenu.OnChange`: `/nbz …` is intercepted before `ChatPlayer`,
   forwarded as `C2S_ADMIN_REQUEST`, and the server validates the identity and
   the geometry. Non-admins get `NBZ error: not an admin`; the zone file is not
   touched.
7. **H2/H3** deliberately do not override `SetIsColliding`, and the client
   action condition reads the hologram flag rather than `IsColliding()`, so
   SimpleGroup's `SetIsColliding(false)` cannot erase the zone decision.
8. **Kit detection is semantic, not name-based.** `ItemBase.IsBasebuildingKit()`
   is treated as the equivalent of inheriting `KitBase`; `allowedTypes` still
   wins. SimpleGroup's `LFPG_FlagKit_T1` extends `ItemBase` but overrides this
   method, and §11.5 requires it to be denied; no mod class name is hardcoded.
9. **Deploy subject for tents and kits is the item.** A tent item becomes the
   deployed tent (vanilla keeps the item), and a kit's projection can be a
   shared placeholder (`MediumTent_GreenPlacing` inherits `MediumTentPlacing`).
   Other deployables use the projection entity, which keeps a blocked tool
   (`Shovel`) from vetoing an allowed `GardenPlotPlacing`.
10. **Missing `enabled` is rejected from the raw JSON.** `JsonSerializer` does
   not expose key presence, so the validator counts `"enabled"` occurrences
   against the declared zone count and rejects the whole file when one is
   missing. The deserializer default is still `true`, so even a bypass cannot
   turn a zone off silently. Our own writer always emits the key.

## Review round 1 fixes

Review round 1 (Sol; kept outside the repo) found one P0 and eight P1s. All were fixed:

| Finding | Fix |
|---|---|
| P0 `GetConstructionBasic()` called on `Object` | `NBZ_Api.c:DenyConstructionTarget` now casts to `EntityAI` first and null-checks the result. |
| P1 `/nbz circle` crashed on null `center` | The admin circle now allocates `center` and `points` before `Insert`. |
| P1 interrupted save could boot an empty zone file | On boot, a missing live file is restored from a validated `.bak` before seed/empty; on save, the current file is validated before it replaces `.bak` (a corrupt live file keeps the last good backup). |
| P1 missing `enabled` silently disabled a zone | `NBZ_ZoneJson` defaults `enabled` to `true`; an explicit `false` still disables. Missing key activates the zone (fail-closed), not disables it. |
| P1 polygon area lost small polygons at large coordinates | `PolygonAreaAbs` uses coordinates relative to the first vertex. |
| P1 8 MiB read limit truncated valid schema-size files | `MAX_FILE_BYTES` raised to 32 MiB (schema max ~26 MiB). |
| P1 a blocked held tool vetoed an allowed projection | Subject selection is projection-first; the held item is used only when there is no projection (`GardenPlotPlacing` with a blocked `Shovel` now allowed). |
| P1 `Rebuilding` ignored an allowed parent building | The Rebuilding branch checks `allowedTypes` against the parent building before consulting `blockRebuilding`. |
| P1 barbed wire allowed when the manager is missing | `NBZ_BarbedWireGate.Denied` fails closed on a server with no manager before reading `blockBarbedWire`. |
| P2 hologram cache cleared the blocked flag | The cache return now happens before `m_NBZ_Blocked` is reset. |
| P2 server reserialized a snapshot per client request | Server-side 5 s per-identity sync throttle added (`AllowSyncRequest`). |
| P2 `PART_CONFLICTED` missing when vanilla already failed | `CanBuildPartEx` now applies the zone mask even when `super` returned false. |

## Review round 2 fixes

Review round 2 (last permitted round) found 0 P0 and 6 P1s. All were fixed:

| Finding | Fix |
|---|---|
| P1 SimpleGroup `LFPG_FlagKit_T1` was not blocked | Subject detection now treats any `ItemBase` whose `IsBasebuildingKit()` is true as a kit, unless `allowedTypes` exempts it. Vanilla kits and SimpleGroup's `Inventory_Base` kit both report true. The deploy subject is the item for kits/tents. |
| P1 an allowed `MediumTent_Green` was blocked by its shared placement projection | Deploy subject selection is now: item for `TentBase` and base-building kits, projection for everything else. A tent item stays the deployed object, so its `allowedTypes` entry wins; the projection is only the footprint. |
| P1 valid 257-chunk snapshot rejected by the client | The client accepts up to `MAX_ZONES` chunks, the same bound the server can emit (one 512-vertex polyline per 8 KB chunk). |
| P1 missing `enabled` key still accepted | `NBZ_ZoneValidator.HasEnabledForEveryZone` rejects a file whose raw JSON has fewer `"enabled"` keys than declared zones; this forces the `.bak` path instead of trusting the default. |
| P1 32 MiB limit still below the schema maximum | `MAX_FILE_BYTES` raised to 64 MiB (measured worst case 37,036,047 bytes). |
| P1 a failed `.bak` copy discarded validated zones | If the live file is missing and the `.bak` validates but cannot be copied, the server now builds its index from the validated backup in memory. |
| P2 duplicate denial messages | A received `S2C_NOTIFY_DENIED` now stamps the local throttle, so the hologram does not immediately show a second message. |

The remaining R2 P2 (a polyline query tests every segment of a candidate zone
instead of only the segment whose cell matched) is accepted: the grid still
narrows candidates, the exact test is the same geometry §3 requires, and the
self-test command measures the result against the §10 budget.

No third review round was run (BRIEF caps the review at two rounds).

## Open points

- **Packaged default read from the PBO.** `SeedFromPackagedDefault` tries
  `OpenFile("NoBuildZone/defaults/zones_<world>.json")` (no `FileExist`
  precondition). If the engine refuses PBO files here, the server logs a WARN
  and writes an empty profile zone file. The generated-`.c` fallback from §4 is
  not implemented because the Chernarus JSON is produced by the map2zones
  branch and the brief forbids creating it here. Must be checked on a dedicated
  server before shipping.
- **Fence/wire component positions.** Barbed wire and build-part gates use the
  parent entity's `GetPosition()`, per PLAN §5. A zone that only clips a large
  fence's far corner is therefore not detected for part building (PLAN only
  requires footprint corners for deploy holograms).
- **`LIST` is capped at 3500 characters** so a 2000-zone file cannot produce an
  oversized chat/RPC string. The future UI should use paged data.

## Gate output

Command (from BRIEF):

```
python <knowledge-pack>/tools/dayz-script-validator/scripts/script_validator.py <repo> --vanilla-root <vanilla 1.30 scripts> --external-scripts <SimpleGroup checkout>
```

Result: `exit=0`, `status=PASS`, **0 errors**, **0 warnings**, 18 files scanned.
