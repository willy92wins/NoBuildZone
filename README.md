# NoBuildZone

NoBuildZone is a source project for a DayZ mod that blocks configured base-building and placement operations for configured object classes inside configurable zones. It does not block every object: the acceptance documentation lists normally allowed objects, including barrels, crates, and shelters, inside a zone. It has server and client components: load the mod on the server and on every client. It is not a server-only mod.

The repository contains source and documentation, with no published GitHub releases. Native acceptance and production readiness remain to be verified.

## Installation

Install from source using your DayZ mod build and packaging workflow. The server and clients must run compatible NoBuildZone builds. See [TESTING](docs/TESTING.md) for the current verification procedure; it loads the mod on both the DayZDiag client and server with `-filePatching` and does not use DIAG instant build.

## Configuration

Runtime files live in `NoBuildZone/` inside the server profile. The test layout uses `.server/<instance>/server-profiles/NoBuildZone/`.

- `settings.json` holds server settings and the `admins` list of Steam64 IDs. Example: [examples/settings.json](examples/settings.json).
- `zones_<world>.json` is the persistent zone configuration for the active world. Example: [examples/zones_example.json](examples/zones_example.json). The zone schema is in [docs/PLAN.md](docs/PLAN.md) §4.

Zones can be circles, polylines with a width, or polygons. The packaged ChernarusPlus default consists of polygons covering the coast and islands.

## Administration

Administrative changes use chat commands in the `/nbz` namespace. There is no admin GUI. Administrative operations are intended for Steam64 IDs configured in `admins`; the acceptance plan includes checking non-admin denial and unchanged zone files.

For example, the acceptance plan exercises `/nbz circle 50` to create a 50 m circle at the admin's position. `LIST` output is capped at 3,500 characters. Design and implementation details are in [docs/PLAN.md](docs/PLAN.md) and [docs/IMPL_NOTES.md](docs/IMPL_NOTES.md).

## Packaged defaults and first start

At startup, the server selects zone data for the world in this order:

1. If the live profile file `NoBuildZone/zones_<world>.json` exists, the server validates and uses it when valid. If rejected, it tries the last good `.bak` without overwriting the invalid live file. If neither validates, it applies the configured `onLoadError` policy (see [docs/PLAN.md](docs/PLAN.md) section 4).
2. If the live file is missing and a validated `.bak` backup exists, the server restores the backup to the live path. If the restore-to-disk copy fails, the server loads the validated backup in memory instead of proceeding to the packaged default or an empty file.
3. Only when neither a live file nor a valid backup is available does the server attempt to copy the packaged default `NoBuildZone/defaults/zones_<world>.json` into the profile; see [defaults/README.md](defaults/README.md).

The ChernarusPlus package is `zones_chernarusplus.json`, covering only the coast and islands. Existing profile files, including a validated backup that was restored or loaded in memory, take precedence over packaged defaults. Before updating, back up your existing zones and carefully incorporate new packaged zones into the existing profile JSON; do not delete the live file to pick up a new default. Deleting it can allow an older valid `.bak` to be restored before the packaged default is considered.

If no packaged default exists for the world, or the packaged file cannot be read, the server logs a warning and creates an empty profile zone file. Reading a packaged default from the PBO still requires validation on a dedicated server.

A message that the profile was seeded or copied from the packaged default is not by itself proof that zones loaded or are active. For a normal live-file load, check the server RPT for the `[NoBuildZone] zones loaded: N zones` line and compare N with the expected zone count. Backup recovery can instead report its recovery warning without a normal load-count line. In either case, verify the expected zones and carry out the acceptance blocking tests in [docs/TESTING.md](docs/TESTING.md) with an isolated client/server setup; this README makes no claim that native acceptance has been completed.
